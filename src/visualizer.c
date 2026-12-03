#include "raylib.h"

#define TSF_IMPLEMENTATION
#include "tsf.h"

#define TML_IMPLEMENTATION
#include "tml.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#define SAMPLE_RATE     44100
#define MAX_KEYS        128
#define MAX_CHANNELS    16
#define MAX_BARS        2048
#define MAX_PARTICLES   1024
#define MAX_RIPPLES     128
#define SCOPE_SAMPLES   256
#define SPECTRUM_BANDS  24

#define SCREEN_WIDTH    1280
#define SCREEN_HEIGHT   720
#define HUD_HEIGHT      96.0f
#define KEYBOARD_HEIGHT 130.0f
#define SCROLL_SPEED    240.0f

// 瀑布流光条
typedef struct {
    int key;
    int channel;
    float y;
    float height;
    float velocity;
    bool active;
    bool growing;
} NoteBar;

// 弹奏火花粒子
typedef struct {
    Vector2 pos;
    Vector2 vel;
    Color color;
    float life;
    float maxLife;
    float size;
    bool active;
} Particle;

// 琴键撞击波纹
typedef struct {
    Vector2 pos;
    float radius;
    float maxRadius;
    Color color;
    float alpha;
    bool active;
} Ripple;

// 键盘几何布局缓存
typedef struct {
    float keyboardY;
    float keyX[MAX_KEYS];
    float keyW[MAX_KEYS];
} KeyboardLayout;

// 应用程序核心上下文
typedef struct {
    // 音频引擎与乐谱状态
    tsf* soundFont;
    tml_message* midiRoot;
    tml_message* midiCursor;
    double currentMsec;
    double totalMsec;
    volatile bool isPaused;
    volatile bool isSeeking;

    // 用户控制参数
    char currentSf2Name[256];
    char currentMidName[256];
    float masterVolume;
    float playbackSpeed;
    bool loopEnabled;

    // 交互状态
    int mouseLastKey;
    bool isDraggingSeekbar;
    float smoothVoices;

    // 16 通道与视觉状态
    bool keyPressed[MAX_KEYS];
    int keyChannel[MAX_KEYS];
    float keyGlow[MAX_KEYS];
    float channelActivity[MAX_CHANNELS];
    NoteBar bars[MAX_BARS];
    Particle particles[MAX_PARTICLES];
    Ripple ripples[MAX_RIPPLES];
    KeyboardLayout layout;

    // 实时音频示波器与频谱数据（音频线程写，渲染线程读）
    float scopeBuffer[SCOPE_SAMPLES];
    volatile int scopeWritePos;
    float smoothBands[SPECTRUM_BANDS];
} AppContext;

static AppContext* g_AudioCtx = NULL;

// ============================================================================
// 基础工具与 16 通道配色表
// ============================================================================

static Color GetChannelColor(int channel) {
    static const Color palette[MAX_CHANNELS] = {
        {   0, 229, 255, 255 }, // CH 1: 霓虹青 (主旋律常用)
        { 255,  85, 170, 255 }, // CH 2: 赛博粉
        { 120, 255, 110, 255 }, // CH 3: 荧光绿
        { 255, 195,  45, 255 }, // CH 4: 琥珀金
        { 175, 115, 255, 255 }, // CH 5: 电光紫
        { 255, 110,  70, 255 }, // CH 6: 珊瑚橙
        {  70, 165, 255, 255 }, // CH 7: 钴蓝色
        { 255, 240,  90, 255 }, // CH 8: 柠檬黄
        {  45, 235, 185, 255 }, // CH 9: 碧玉青
        { 255, 145,  50, 255 }, // CH 10: 打击乐橙 (图例展示)
        { 235, 110, 245, 255 }, // CH 11: 兰花紫
        { 165, 245,  70, 255 }, // CH 12: 青柠绿
        {  95, 215, 245, 255 }, // CH 13: 冰川蓝
        { 255, 125, 135, 255 }, // CH 14: 蔷薇红
        { 205, 165, 255, 255 }, // CH 15: 薰衣草
        { 245, 215, 145, 255 }  // CH 16: 香槟金
    };
    if (channel < 0) channel = 0;
    return palette[channel % MAX_CHANNELS];
}

static bool IsBlackKey(int midiNote) {
    int n = midiNote % 12;
    return (n == 1 || n == 3 || n == 6 || n == 8 || n == 10);
}

static const char* FormatTime(double msec) {
    int totalSec = (int)(msec / 1000.0);
    if (totalSec < 0) totalSec = 0;
    return TextFormat("%02d:%02d", totalSec / 60, totalSec % 60);
}

static void CopySafeFileName(char* dest, size_t destSize, const char* path) {
    const char* fileName = GetFileName(path);
    strncpy(dest, fileName ? fileName : path, destSize - 1);
    dest[destSize - 1] = '\0';
}

// ============================================================================
// 特效生成与播放控制
// ============================================================================

static void SpawnSpark(AppContext* ctx, float x, float y, Color color, int count) {
    for (int c = 0; c < count; c++) {
        for (int i = 0; i < MAX_PARTICLES; i++) {
            if (!ctx->particles[i].active) {
                float angle = GetRandomValue(-160, -20) * DEG2RAD;
                float speed = (float)GetRandomValue(40, 190);
                ctx->particles[i].pos = (Vector2){ x + GetRandomValue(-4, 4), y };
                ctx->particles[i].vel = (Vector2){ cosf(angle) * speed, sinf(angle) * speed };
                ctx->particles[i].color = color;
                ctx->particles[i].maxLife = GetRandomValue(25, 55) / 100.0f;
                ctx->particles[i].life = ctx->particles[i].maxLife;
                ctx->particles[i].size = (float)GetRandomValue(2, 4);
                ctx->particles[i].active = true;
                break;
            }
        }
    }
}

static void SpawnRipple(AppContext* ctx, float x, float y, Color color) {
    for (int i = 0; i < MAX_RIPPLES; i++) {
        if (!ctx->ripples[i].active) {
            ctx->ripples[i].pos = (Vector2){ x, y };
            ctx->ripples[i].radius = 4.0f;
            ctx->ripples[i].maxRadius = 38.0f;
            ctx->ripples[i].color = color;
            ctx->ripples[i].alpha = 0.85f;
            ctx->ripples[i].active = true;
            break;
        }
    }
}

static void SeekMidiTo(AppContext* ctx, double targetMsec) {
    if (targetMsec < 0.0) targetMsec = 0.0;
    if (targetMsec > ctx->totalMsec) targetMsec = ctx->totalMsec;

    ctx->isSeeking = true;

    tsf_note_off_all(ctx->soundFont);
    memset(ctx->keyPressed, 0, sizeof(ctx->keyPressed));
    memset(ctx->keyGlow, 0, sizeof(ctx->keyGlow));
    memset(ctx->channelActivity, 0, sizeof(ctx->channelActivity));
    memset(ctx->bars, 0, sizeof(ctx->bars));

    tml_message* msg = ctx->midiRoot;
    while (msg && msg->time < targetMsec) {
        if (msg->type == TML_PROGRAM_CHANGE) {
            tsf_channel_set_presetnumber(ctx->soundFont, msg->channel, msg->program, (msg->channel == 9));
        } else if (msg->type == TML_CONTROL_CHANGE) {
            tsf_channel_midi_control(ctx->soundFont, msg->channel, msg->control, msg->control_value);
        }
        msg = msg->next;
    }

    ctx->midiCursor = msg;
    ctx->currentMsec = targetMsec;
    ctx->isSeeking = false;
}

static bool LoadSoundFontFile(AppContext* ctx, const char* path) {
    tsf* newSf2 = tsf_load_filename(path);
    if (!newSf2) return false;

    ctx->isSeeking = true;
    if (ctx->soundFont) tsf_close(ctx->soundFont);

    ctx->soundFont = newSf2;
    tsf_channel_set_bank_preset(ctx->soundFont, 9, 128, 0);
    tsf_set_output(ctx->soundFont, TSF_STEREO_INTERLEAVED, SAMPLE_RATE, 0.0f);
    tsf_set_volume(ctx->soundFont, ctx->masterVolume);

    CopySafeFileName(ctx->currentSf2Name, sizeof(ctx->currentSf2Name), path);
    if (ctx->midiRoot) SeekMidiTo(ctx, ctx->currentMsec);
    ctx->isSeeking = false;
    return true;
}

static bool LoadMidiFile(AppContext* ctx, const char* path) {
    tml_message* newMid = tml_load_filename(path);
    if (!newMid) return false;

    ctx->isSeeking = true;
    if (ctx->soundFont) tsf_note_off_all(ctx->soundFont);
    if (ctx->midiRoot) tml_free(ctx->midiRoot);

    ctx->midiRoot = newMid;
    ctx->midiCursor = newMid;
    ctx->totalMsec = 1.0;
    for (tml_message* m = ctx->midiRoot; m != NULL; m = m->next) {
        if (m->time > ctx->totalMsec) ctx->totalMsec = m->time;
    }

    CopySafeFileName(ctx->currentMidName, sizeof(ctx->currentMidName), path);
    SeekMidiTo(ctx, 0.0);
    ctx->isPaused = false;
    ctx->isSeeking = false;
    return true;
}

// ============================================================================
// 音频流后台线程回调（合成波形 + 捕获示波器采样）
// ============================================================================

static void AudioInputCallback(void* bufferData, unsigned int frames) {
    float* stream = (float*)bufferData;
    AppContext* ctx = g_AudioCtx;

    if (!ctx || !ctx->soundFont || ctx->isPaused || ctx->isSeeking) {
        memset(stream, 0, frames * 2 * sizeof(float));
        if (ctx) {
            for (unsigned int i = 0; i < frames; i++) {
                ctx->scopeBuffer[ctx->scopeWritePos] = 0.0f;
                ctx->scopeWritePos = (ctx->scopeWritePos + 1) % SCOPE_SAMPLES;
            }
        }
        return;
    }

    const int sampleBlock = 64;
    for (unsigned int framesLeft = frames; framesLeft > 0; ) {
        int samplesToRender = (framesLeft < (unsigned int)sampleBlock) ? (int)framesLeft : sampleBlock;
        ctx->currentMsec += samplesToRender * (1000.0 / SAMPLE_RATE) * ctx->playbackSpeed;

        while (ctx->midiCursor && ctx->currentMsec >= ctx->midiCursor->time) {
            tml_message* msg = ctx->midiCursor;
            int key = msg->key;
            int ch = msg->channel & 0x0F;

            switch (msg->type) {
                case TML_PROGRAM_CHANGE:
                    tsf_channel_set_presetnumber(ctx->soundFont, ch, msg->program, (ch == 9));
                    break;
                case TML_NOTE_ON:
                    if (msg->velocity > 0) {
                        float vel = msg->velocity / 127.0f;
                        tsf_channel_note_on(ctx->soundFont, ch, key, vel);
                        ctx->channelActivity[ch] = 1.0f;
                        if (ch != 9 && key >= 0 && key < MAX_KEYS) {
                            ctx->keyPressed[key] = true;
                            ctx->keyChannel[key] = ch;
                            ctx->keyGlow[key] = vel;
                        }
                    } else {
                        tsf_channel_note_off(ctx->soundFont, ch, key);
                        if (ch != 9 && key >= 0 && key < MAX_KEYS) {
                            ctx->keyPressed[key] = false;
                        }
                    }
                    break;
                case TML_NOTE_OFF:
                    tsf_channel_note_off(ctx->soundFont, ch, key);
                    if (ch != 9 && key >= 0 && key < MAX_KEYS) {
                        ctx->keyPressed[key] = false;
                    }
                    break;
                case TML_PITCH_BEND:
                    tsf_channel_set_pitchwheel(ctx->soundFont, ch, msg->pitch_bend);
                    break;
                case TML_CONTROL_CHANGE:
                    tsf_channel_midi_control(ctx->soundFont, ch, msg->control, msg->control_value);
                    break;
            }
            ctx->midiCursor = msg->next;
        }

        tsf_render_float(ctx->soundFont, stream, samplesToRender, 0);

        // 将立体声混音后的单声道采样写入环形示波器缓冲区
        for (int i = 0; i < samplesToRender; i++) {
            float mono = 0.5f * (stream[i * 2] + stream[i * 2 + 1]);
            ctx->scopeBuffer[ctx->scopeWritePos] = mono;
            ctx->scopeWritePos = (ctx->scopeWritePos + 1) % SCOPE_SAMPLES;
        }

        framesLeft -= (unsigned int)samplesToRender;
        stream += samplesToRender * 2;
    }
}

// ============================================================================
// 初始化与资源清理
// ============================================================================

static void CalculateKeyboardLayout(KeyboardLayout* layout) {
    layout->keyboardY = SCREEN_HEIGHT - KEYBOARD_HEIGHT;
    float whiteKeyWidth = (float)SCREEN_WIDTH / 52.0f;
    int whiteIndex = 0;

    for (int k = 21; k <= 108; k++) {
        if (!IsBlackKey(k)) {
            layout->keyX[k] = whiteIndex * whiteKeyWidth;
            layout->keyW[k] = whiteKeyWidth;
            whiteIndex++;
        } else {
            layout->keyW[k] = whiteKeyWidth * 0.62f;
            layout->keyX[k] = whiteIndex * whiteKeyWidth - (layout->keyW[k] * 0.5f);
        }
    }
}

static bool InitAppContext(AppContext* ctx, const char* sf2Path, const char* midPath) {
    memset(ctx, 0, sizeof(AppContext));
    ctx->masterVolume = 1.0f;
    ctx->playbackSpeed = 1.0f;
    ctx->loopEnabled = true;
    ctx->mouseLastKey = -1;
    ctx->totalMsec = 1.0;

    CalculateKeyboardLayout(&ctx->layout);

    if (!LoadSoundFontFile(ctx, sf2Path)) {
        TraceLog(LOG_ERROR, "Failed to load SoundFont: %s", sf2Path);
        return false;
    }
    if (!LoadMidiFile(ctx, midPath)) {
        TraceLog(LOG_ERROR, "Failed to load MIDI: %s", midPath);
        tsf_close(ctx->soundFont);
        return false;
    }
    return true;
}

static void CleanupAppContext(AppContext* ctx) {
    if (ctx->midiRoot) tml_free(ctx->midiRoot);
    if (ctx->soundFont) tsf_close(ctx->soundFont);
}

// ============================================================================
// 逻辑更新过程
// ============================================================================

static void HandleFileDrop(AppContext* ctx) {
    if (!IsFileDropped()) return;

    FilePathList dropped = LoadDroppedFiles();
    for (unsigned int i = 0; i < dropped.count; i++) {
        const char* file = dropped.paths[i];
        if (IsFileExtension(file, ".mid") || IsFileExtension(file, ".midi")) {
            LoadMidiFile(ctx, file);
        } else if (IsFileExtension(file, ".sf2")) {
            LoadSoundFontFile(ctx, file);
        }
    }
    UnloadDroppedFiles(dropped);
}

static void UpdateInputAndControls(AppContext* ctx, Rectangle seekBarRect, Rectangle seekHitBox, bool* outIsHoverSeek) {
    if (!ctx->isPaused && ctx->currentMsec >= ctx->totalMsec) {
        SeekMidiTo(ctx, 0.0);
        if (!ctx->loopEnabled) ctx->isPaused = true;
    }

    if (IsKeyPressed(KEY_SPACE)) ctx->isPaused = !ctx->isPaused;
    if (IsKeyPressed(KEY_LEFT))  SeekMidiTo(ctx, ctx->currentMsec - 5000.0);
    if (IsKeyPressed(KEY_RIGHT)) SeekMidiTo(ctx, ctx->currentMsec + 5000.0);
    if (IsKeyPressed(KEY_L))     ctx->loopEnabled = !ctx->loopEnabled;
    if (IsKeyPressed(KEY_ONE))   ctx->playbackSpeed = 0.5f;
    if (IsKeyPressed(KEY_TWO))   ctx->playbackSpeed = 1.0f;
    if (IsKeyPressed(KEY_THREE)) ctx->playbackSpeed = 1.5f;

    if (IsKeyPressed(KEY_UP)) {
        ctx->masterVolume = fminf(2.0f, ctx->masterVolume + 0.1f);
        tsf_set_volume(ctx->soundFont, ctx->masterVolume);
    }
    if (IsKeyPressed(KEY_DOWN)) {
        ctx->masterVolume = fmaxf(0.0f, ctx->masterVolume - 0.1f);
        tsf_set_volume(ctx->soundFont, ctx->masterVolume);
    }

    Vector2 mousePos = GetMousePosition();
    bool isHoverSeek = CheckCollisionPointRec(mousePos, seekHitBox);
    *outIsHoverSeek = isHoverSeek;

    if (isHoverSeek && IsMouseButtonPressed(MOUSE_LEFT_BUTTON)) {
        ctx->isDraggingSeekbar = true;
    }
    if (ctx->isDraggingSeekbar) {
        if (IsMouseButtonDown(MOUSE_LEFT_BUTTON)) {
            float ratio = fmaxf(0.0f, fminf(1.0f, (mousePos.x - seekBarRect.x) / seekBarRect.width));
            SeekMidiTo(ctx, ratio * ctx->totalMsec);
        } else {
            ctx->isDraggingSeekbar = false;
        }
    }

    float kbY = ctx->layout.keyboardY;
    int hoveredKey = -1;
    if (mousePos.y >= kbY && mousePos.y <= SCREEN_HEIGHT) {
        for (int k = 21; k <= 108; k++) {
            if (IsBlackKey(k) && CheckCollisionPointRec(mousePos, (Rectangle){ ctx->layout.keyX[k], kbY, ctx->layout.keyW[k], KEYBOARD_HEIGHT * 0.62f })) {
                hoveredKey = k;
                break;
            }
        }
        if (hoveredKey == -1) {
            for (int k = 21; k <= 108; k++) {
                if (!IsBlackKey(k) && CheckCollisionPointRec(mousePos, (Rectangle){ ctx->layout.keyX[k], kbY, ctx->layout.keyW[k], KEYBOARD_HEIGHT })) {
                    hoveredKey = k;
                    break;
                }
            }
        }
    }

    if (IsMouseButtonDown(MOUSE_LEFT_BUTTON) && !ctx->isDraggingSeekbar && hoveredKey != -1) {
        if (hoveredKey != ctx->mouseLastKey) {
            if (ctx->mouseLastKey != -1) {
                tsf_note_off(ctx->soundFont, 0, ctx->mouseLastKey);
                ctx->keyPressed[ctx->mouseLastKey] = false;
            }
            tsf_note_on(ctx->soundFont, 0, hoveredKey, 0.9f);
            ctx->keyPressed[hoveredKey] = true;
            ctx->keyChannel[hoveredKey] = 0;
            ctx->keyGlow[hoveredKey] = 0.9f;
            ctx->channelActivity[0] = 1.0f;
            ctx->mouseLastKey = hoveredKey;
        }
    } else if (ctx->mouseLastKey != -1) {
        tsf_note_off(ctx->soundFont, 0, ctx->mouseLastKey);
        ctx->keyPressed[ctx->mouseLastKey] = false;
        ctx->mouseLastKey = -1;
    }
}

static void UpdateVisualEffects(AppContext* ctx, float dt) {
    float kbY = ctx->layout.keyboardY;

    // 16 通道活跃指示灯衰减
    for (int ch = 0; ch < MAX_CHANNELS; ch++) {
        if (ctx->channelActivity[ch] > 0.0f) {
            ctx->channelActivity[ch] = fmaxf(0.0f, ctx->channelActivity[ch] - 3.5f * dt);
        }
    }

    if (!ctx->isPaused) {
        for (int k = 21; k <= 108; k++) {
            bool pressed = ctx->keyPressed[k];
            int ch = ctx->keyChannel[k];
            // 黑键固定用赛博红/粉，白键使用通道色
            Color sparkColor = IsBlackKey(k) ? (Color){ 255, 75, 145, 255 } : GetChannelColor(ch);
            float centerX = ctx->layout.keyX[k] + ctx->layout.keyW[k] * 0.5f;

            int growingIdx = -1;
            for (int i = 0; i < MAX_BARS; i++) {
                if (ctx->bars[i].active && ctx->bars[i].growing && ctx->bars[i].key == k) {
                    growingIdx = i;
                    break;
                }
            }

            if (pressed) {
                if (growingIdx != -1) {
                    // 若同一琴键被不同通道接力按下，更新光条颜色
                    ctx->bars[growingIdx].channel = ch;
                    ctx->bars[growingIdx].y -= SCROLL_SPEED * dt;
                    ctx->bars[growingIdx].height += SCROLL_SPEED * dt;
                    if (GetRandomValue(0, 100) < 35) {
                        SpawnSpark(ctx, centerX, kbY, sparkColor, 1);
                    }
                } else {
                    for (int i = 0; i < MAX_BARS; i++) {
                        if (!ctx->bars[i].active) {
                            ctx->bars[i] = (NoteBar){ k, ch, kbY, 2.0f, ctx->keyGlow[k], true, true };
                            break;
                        }
                    }
                    SpawnSpark(ctx, centerX, kbY, sparkColor, 8);
                    SpawnRipple(ctx, centerX, kbY, sparkColor);
                }
            } else {
                if (growingIdx != -1) ctx->bars[growingIdx].growing = false;
                if (ctx->keyGlow[k] > 0.0f) {
                    ctx->keyGlow[k] = fmaxf(0.0f, ctx->keyGlow[k] - 4.5f * dt);
                }
            }
        }

        for (int i = 0; i < MAX_BARS; i++) {
            if (ctx->bars[i].active && !ctx->bars[i].growing) {
                ctx->bars[i].y -= SCROLL_SPEED * dt;
                if (ctx->bars[i].y + ctx->bars[i].height < HUD_HEIGHT) {
                    ctx->bars[i].active = false;
                }
            }
        }
    }

    for (int i = 0; i < MAX_PARTICLES; i++) {
        if (!ctx->particles[i].active) continue;
        ctx->particles[i].pos.x += ctx->particles[i].vel.x * dt;
        ctx->particles[i].pos.y += ctx->particles[i].vel.y * dt;
        ctx->particles[i].vel.y += 180.0f * dt;
        ctx->particles[i].vel.x *= 0.96f;
        ctx->particles[i].life -= dt;
        if (ctx->particles[i].life <= 0.0f) ctx->particles[i].active = false;
    }

    for (int i = 0; i < MAX_RIPPLES; i++) {
        if (!ctx->ripples[i].active) continue;
        ctx->ripples[i].radius += 110.0f * dt;
        ctx->ripples[i].alpha -= 2.2f * dt;
        if (ctx->ripples[i].alpha <= 0.0f) ctx->ripples[i].active = false;
    }
}

// ============================================================================
// 分层渲染过程
// ============================================================================

static void DrawBackgroundGrid(const KeyboardLayout* layout) {
    for (int k = 24; k <= 108; k += 12) {
        DrawLine((int)layout->keyX[k], (int)HUD_HEIGHT, (int)layout->keyX[k], (int)layout->keyboardY, Fade(WHITE, 0.06f));
        DrawText(TextFormat("C%d", (k / 12) - 1), (int)layout->keyX[k] + 4, (int)layout->keyboardY - 20, 12, Fade(WHITE, 0.22f));
    }
}

static void DrawWaterfallAndParticles(const AppContext* ctx) {
    float kbY = ctx->layout.keyboardY;

    // 瀑布流光条（按 16 通道独立着色）
    for (int i = 0; i < MAX_BARS; i++) {
        if (!ctx->bars[i].active || ctx->bars[i].height < 4.0f) continue;
        int k = ctx->bars[i].key;
        Color baseCol = IsBlackKey(k) ? (Color){ 255, 75, 145, 235 } : GetChannelColor(ctx->bars[i].channel);
        baseCol.a = 235;
        
        float drawBottom = fminf(kbY, ctx->bars[i].y + ctx->bars[i].height);
        float drawHeight = drawBottom - ctx->bars[i].y;
        if (drawHeight <= 0) continue;

        Rectangle rect = { ctx->layout.keyX[k] + 1.5f, ctx->bars[i].y, ctx->layout.keyW[k] - 3.0f, drawHeight };
        DrawRectangleRounded(rect, 0.3f, 6, baseCol);

        Rectangle core = { rect.x + rect.width * 0.28f, rect.y + 2, rect.width * 0.44f, drawHeight - 4 };
        if (core.height > 4) DrawRectangleRounded(core, 0.3f, 4, Fade(WHITE, 0.48f));
    }

    // 叠加混合特效层（按对应通道颜色发光）
    BeginBlendMode(BLEND_ADDITIVE);
    DrawLineEx((Vector2){ 0, kbY }, (Vector2){ (float)SCREEN_WIDTH, kbY }, 2.0f, (Color){ 0, 200, 255, 130 });

    for (int k = 21; k <= 108; k++) {
        if (ctx->keyGlow[k] > 0.01f) {
            Color glow = IsBlackKey(k) ? (Color){ 255, 70, 140, 255 } : GetChannelColor(ctx->keyChannel[k]);
            glow.a = (unsigned char)(160 * ctx->keyGlow[k]);
            DrawCircleGradient((int)(ctx->layout.keyX[k] + ctx->layout.keyW[k] * 0.5f), (int)kbY, ctx->layout.keyW[k] * 1.5f, glow, BLANK);
        }
    }

    for (int i = 0; i < MAX_RIPPLES; i++) {
        if (ctx->ripples[i].active) {
            DrawCircleLinesV(ctx->ripples[i].pos, ctx->ripples[i].radius, Fade(ctx->ripples[i].color, ctx->ripples[i].alpha));
        }
    }

    for (int i = 0; i < MAX_PARTICLES; i++) {
        if (ctx->particles[i].active) {
            float alpha = ctx->particles[i].life / ctx->particles[i].maxLife;
            DrawCircleV(ctx->particles[i].pos, ctx->particles[i].size * alpha, Fade(ctx->particles[i].color, alpha));
        }
    }
    EndBlendMode();
}

static void DrawPianoKeyboard(const AppContext* ctx) {
    float kbY = ctx->layout.keyboardY;

    // 立体白键（按下时染色为对应 MIDI 通道色）
    for (int k = 21; k <= 108; k++) {
        if (IsBlackKey(k)) continue;
        float glow = ctx->keyGlow[k];
        float pressOffset = ctx->keyPressed[k] ? 3.5f : (glow * 2.0f);
        Color chCol = GetChannelColor(ctx->keyChannel[k]);

        Color keyColor = {
            (unsigned char)(238 + (chCol.r - 238) * glow * 0.75f),
            (unsigned char)(240 + (chCol.g - 240) * glow * 0.75f),
            (unsigned char)(245 + (chCol.b - 245) * glow * 0.75f),
            255
        };
        DrawRectangleRec((Rectangle){ ctx->layout.keyX[k], kbY, ctx->layout.keyW[k] - 1, KEYBOARD_HEIGHT }, (Color){ 115, 120, 130, 255 });
        DrawRectangleRec((Rectangle){ ctx->layout.keyX[k], kbY + pressOffset, ctx->layout.keyW[k] - 1, KEYBOARD_HEIGHT - 6.0f }, keyColor);
    }

    // 立体黑键（按下时恢复固定的赛博粉/红色高亮）
    for (int k = 21; k <= 108; k++) {
        if (!IsBlackKey(k)) continue;
        float glow = ctx->keyGlow[k];
        float h = KEYBOARD_HEIGHT * 0.62f;
        float pressOffset = ctx->keyPressed[k] ? 2.5f : (glow * 1.5f);

        DrawRectangleRounded((Rectangle){ ctx->layout.keyX[k] + 2, kbY + 2, ctx->layout.keyW[k], h }, 0.15f, 4, Fade(BLACK, 0.5f));
        Color keyColor = {
            (unsigned char)(26 + 229 * glow),
            (unsigned char)(28 + 47 * glow),
            (unsigned char)(34 + 111 * glow),
            255
        };
        DrawRectangleRounded((Rectangle){ ctx->layout.keyX[k], kbY + pressOffset, ctx->layout.keyW[k], h }, 0.15f, 4, keyColor);
    }
}

// 绘制实时音频频谱柱与波形示波器
static void DrawAudioScopeAndSpectrum(AppContext* ctx, Rectangle bounds, float dt) {
    DrawRectangleRounded(bounds, 0.15f, 6, (Color){ 18, 22, 32, 255 });
    DrawRectangleRoundedLinesEx(bounds, 0.15f, 6, 1.0f, Fade(WHITE, 0.12f));

    // 读取环形缓冲区快照
    float samples[SCOPE_SAMPLES];
    int readIdx = ctx->scopeWritePos;
    for (int i = 0; i < SCOPE_SAMPLES; i++) {
        samples[i] = ctx->scopeBuffer[(readIdx + i) % SCOPE_SAMPLES];
    }

    // 1. 计算并绘制多频段动态频谱柱（Goertzel 近似分频能量）
    float bandWidth = (bounds.width - 12.0f) / SPECTRUM_BANDS;
    for (int b = 0; b < SPECTRUM_BANDS; b++) {
        // 频率从低频到高频对数分布
        float freq = 60.0f * powf(2.0f, (float)b * 7.5f / SPECTRUM_BANDS);
        float omega = 2.0f * PI * freq / SAMPLE_RATE;
        float coeff = 2.0f * cosf(omega);
        float s0 = 0.0f, s1 = 0.0f, s2 = 0.0f;

        for (int n = 0; n < SCOPE_SAMPLES; n++) {
            // Hann 窗函数抑制频谱泄漏
            float win = 0.5f * (1.0f - cosf(2.0f * PI * n / (SCOPE_SAMPLES - 1)));
            s0 = samples[n] * win + coeff * s1 - s2;
            s2 = s1;
            s1 = s0;
        }
        float power = sqrtf(fmaxf(0.0f, s1 * s1 + s2 * s2 - s1 * s2 * coeff)) / (SCOPE_SAMPLES * 0.25f);
        float targetMag = fminf(1.0f, powf(power, 0.65f) * 1.6f);

        // 平滑上升与阻尼下落
        if (targetMag > ctx->smoothBands[b]) {
            ctx->smoothBands[b] += (targetMag - ctx->smoothBands[b]) * fminf(1.0f, 28.0f * dt);
        } else {
            ctx->smoothBands[b] += (targetMag - ctx->smoothBands[b]) * fminf(1.0f, 10.0f * dt);
        }

        float barH = ctx->smoothBands[b] * (bounds.height - 8.0f);
        if (barH > 2.0f) {
            Color barCol = ColorFromHSV(190.0f + (float)b * 6.0f, 0.85f, 0.95f);
            DrawRectangleRounded(
                (Rectangle){ bounds.x + 6.0f + b * bandWidth + 1.0f, bounds.y + bounds.height - 4.0f - barH, bandWidth - 2.0f, barH },
                0.3f, 2, Fade(barCol, 0.45f)
            );
        }
    }

    // 2. 叠加实时时域示波器波形线
    float midY = bounds.y + bounds.height * 0.5f;
    float ampScale = bounds.height * 0.44f;
    for (int i = 0; i < SCOPE_SAMPLES - 1; i++) {
        float x1 = bounds.x + 4.0f + ((float)i / (SCOPE_SAMPLES - 1)) * (bounds.width - 8.0f);
        float x2 = bounds.x + 4.0f + ((float)(i + 1) / (SCOPE_SAMPLES - 1)) * (bounds.width - 8.0f);
        float y1 = midY - fmaxf(-1.0f, fminf(1.0f, samples[i] * 2.2f)) * ampScale;
        float y2 = midY - fmaxf(-1.0f, fminf(1.0f, samples[i + 1] * 2.2f)) * ampScale;
        DrawLineEx((Vector2){ x1, y1 }, (Vector2){ x2, y2 }, 1.6f, (Color){ 110, 245, 255, 230 });
    }
}

static void DrawHudAndSeekBar(AppContext* ctx, Rectangle seekBarRect, bool isHoverSeek, float dt) {
    DrawRectangle(0, 0, SCREEN_WIDTH, (int)HUD_HEIGHT, (Color){ 10, 12, 18, 242 });

    // 1. 左侧文件信息 + 16 通道实时指示灯
    BeginScissorMode(16, 0, 340, 66);
    DrawText(TextFormat("SF2 : %s", ctx->currentSf2Name), 18, 8, 18, (Color){ 140, 220, 255, 255 });
    DrawText(TextFormat("MID : %s", ctx->currentMidName), 18, 28, 18, (Color){ 255, 200, 140, 255 });
    EndScissorMode();

    // 16 通道微型色块指示器（CH 1 ~ 16）
    for (int ch = 0; ch < MAX_CHANNELS; ch++) {
        float act = ctx->channelActivity[ch];
        Color c = GetChannelColor(ch);
        float bx = 18.0f + ch * 19.5f;
        float by = 50.0f;
        DrawRectangleRounded((Rectangle){ bx, by, 16.0f, 10.0f }, 0.3f, 2, Fade(c, 0.22f + act * 0.78f));
        if (act > 0.2f) {
            DrawRectangleRoundedLinesEx((Rectangle){ bx - 1, by - 1, 18.0f, 12.0f }, 0.3f, 2, 1.0f, WHITE);
        }
    }

    // 2. 中间控制与时间状态
    const char* ctrlText = TextFormat("SPEED: %.1fx [1/2/3] | VOL: %d%% [UP/DN] | LOOP: %s [L]",
                                      ctx->playbackSpeed, (int)(ctx->masterVolume * 100), ctx->loopEnabled ? "ON" : "OFF");
    DrawText(ctrlText, 380, 12, 15, (Color){ 180, 200, 220, 255 });

    const char* timeStatusText = TextFormat("%s   %s / %s",
                                            ctx->isPaused ? "[PAUSED]" : "[PLAYING]",
                                            FormatTime(ctx->currentMsec), FormatTime(ctx->totalMsec));
    DrawText(timeStatusText, 480, 36, 18, ctx->isPaused ? YELLOW : RAYWHITE);

    // 3. 右侧：实时频谱示波器 + 复音计数
    DrawAudioScopeAndSpectrum(ctx, (Rectangle){ SCREEN_WIDTH - 430, 8, 230, 52 }, dt);

    int activeVoices = tsf_active_voice_count(ctx->soundFont);
    ctx->smoothVoices += (activeVoices - ctx->smoothVoices) * 14.0f * dt;
    DrawText(TextFormat("VOICES: %02d", activeVoices), SCREEN_WIDTH - 185, 10, 18, (Color){ 120, 255, 160, 255 });
    float meterWidth = fminf(165.0f, (ctx->smoothVoices / 64.0f) * 165.0f);
    DrawRectangleRounded((Rectangle){ SCREEN_WIDTH - 185, 36, 165, 12 }, 0.5f, 4, (Color){ 35, 40, 50, 255 });
    if (meterWidth > 2.0f) {
        DrawRectangleRounded((Rectangle){ SCREEN_WIDTH - 185, 36, meterWidth, 12 }, 0.5f, 4, (Color){ 80, 240, 150, 255 });
    }

    // 4. 底部可交互进度条
    float progress = fminf(1.0f, (float)(ctx->currentMsec / ctx->totalMsec));
    float barHeight = (isHoverSeek || ctx->isDraggingSeekbar) ? 10.0f : 6.0f;
    float barY = 78.0f - barHeight * 0.5f;

    DrawRectangleRounded((Rectangle){ seekBarRect.x, barY, seekBarRect.width, barHeight }, 0.5f, 4, (Color){ 45, 50, 65, 255 });
    if (progress > 0.0f) {
        DrawRectangleRounded((Rectangle){ seekBarRect.x, barY, seekBarRect.width * progress, barHeight }, 0.5f, 4, (Color){ 0, 220, 255, 255 });
    }

    float knobX = seekBarRect.x + seekBarRect.width * progress;
    float knobRadius = (isHoverSeek || ctx->isDraggingSeekbar) ? 8.0f : 5.0f;
    DrawCircle((int)knobX, 78, knobRadius, WHITE);
}

// ============================================================================
// 主入口
// ============================================================================

int main(int argc, char** argv) {
    const char* sf2Path = (argc > 1) ? argv[1] : "TimGM6mb.sf2";
    const char* midPath = (argc > 2) ? argv[2] : "LightningStrikes.mid";

    AppContext app = {0};
    if (!InitAppContext(&app, sf2Path, midPath)) {
        return 1;
    }
    g_AudioCtx = &app;

    InitWindow(SCREEN_WIDTH, SCREEN_HEIGHT, "MIDI Waterfall Visualizer Pro");
    SetTargetFPS(60);

    InitAudioDevice();
    SetAudioStreamBufferSizeDefault(4096);
    AudioStream stream = LoadAudioStream(SAMPLE_RATE, 32, 2);
    SetAudioStreamCallback(stream, AudioInputCallback);
    PlayAudioStream(stream);

    const Rectangle seekBarRect = { 20, 74, (float)SCREEN_WIDTH - 40, 10 };
    const Rectangle seekHitBox  = { 20, 68, (float)SCREEN_WIDTH - 40, 22 };

    while (!WindowShouldClose()) {
        float dt = GetFrameTime();
        bool isHoverSeek = false;

        HandleFileDrop(&app);
        UpdateInputAndControls(&app, seekBarRect, seekHitBox, &isHoverSeek);
        UpdateVisualEffects(&app, dt);

        BeginDrawing();
        ClearBackground((Color){ 14, 16, 22, 255 });
        DrawBackgroundGrid(&app.layout);
        DrawWaterfallAndParticles(&app);
        DrawPianoKeyboard(&app);
        DrawHudAndSeekBar(&app, seekBarRect, isHoverSeek, dt);
        EndDrawing();
    }

    g_AudioCtx = NULL;
    UnloadAudioStream(stream);
    CloseAudioDevice();
    CloseWindow();
    CleanupAppContext(&app);
    return 0;
}