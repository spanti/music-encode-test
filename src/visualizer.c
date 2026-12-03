#include "raylib.h"
#include "rlgl.h"

#define TSF_IMPLEMENTATION
#include "tsf.h"

#define TML_IMPLEMENTATION
#include "tml.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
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

#define DEFAULT_LOOKAHEAD_MSEC 2500.0
#define MIN_LOOKAHEAD_MSEC     800.0
#define MAX_LOOKAHEAD_MSEC     6000.0

typedef enum {
    VIEW_FALLING = 0,
    VIEW_RISING  = 1
} ViewMode;

typedef enum {
    PLAY_LIST_LOOP   = 0,
    PLAY_SINGLE_LOOP = 1,
    PLAY_SHUFFLE     = 2
} PlayMode;

typedef struct {
    char path[512];
    char name[256];
} PlaylistEntry;

typedef enum {
    BROWSE_DIR = 0,
    BROWSE_MID = 1,
    BROWSE_SF2 = 2
} BrowseEntryKind;

typedef struct {
    char path[512];
    char name[256];
    BrowseEntryKind kind;
} BrowseEntry;

// 预解析的曲目音符（用于经典下落式 Synthesia 视图）
typedef struct {
    double startMsec;
    double endMsec;
    int key;
    int channel;
    float velocity;
    bool triggered;
} SongNote;

// 节拍/小节参考线
typedef struct {
    double timeMsec;
    bool isMeasure;
} BeatLine;

// 16 通道音色锁定与混音状态
typedef struct {
    bool usedInMidi;
    int midiProgram;
    bool locked;
    int lockedPresetIdx;
    bool muted;
    bool solo;
} ChannelState;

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
    char currentMidPath[512];
    float masterVolume;
    float playbackSpeed;
    PlayMode playMode;

    // 播放列表与文件/文件夹浏览器状态
    PlaylistEntry* playlist;
    int playlistCount;
    int playlistCap;
    int playlistIndex;
    bool showPlaylistPanel;
    float playlistScrollY;

    bool showFileBrowser;
    char browserDir[512];
    bool browserRecursive;
    float browserScrollY;
    BrowseEntry* browserEntries;
    int browserEntryCount;
    int browserEntryCap;
    int browserFolderMidiCount;
    char availableDrives[26];
    int availableDriveCount;

    // 交互状态
    int mouseLastKey;
    int mousePlayPresetIdx;
    bool isDraggingSeekbar;
    float smoothVoices;

    // 视图模式与预解析曲目数据
    ViewMode viewMode;
    double lookaheadMsec;
    SongNote* songNotes;
    int songNoteCount;
    int songNoteCap;
    BeatLine* beatLines;
    int beatLineCount;
    int beatLineCap;

    // 音色锁定 / 替换与悬浮面板状态
    ChannelState channels[MAX_CHANNELS];
    bool globalLockEnabled;
    int globalLockedPresetIdx;
    int presetCount;
    bool showTimbrePanel;
    int selectedChannel; // -1 表示全局旋律通道（跳过 CH10 鼓组）
    char searchQuery[64];
    int searchLen;
    bool searchFocused;
    float presetScrollY;
    int hoveredHudChannel;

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

static Color LerpColor(Color a, Color b, float t) {
    if (t < 0.0f) t = 0.0f;
    if (t > 1.0f) t = 1.0f;
    return (Color){
        (unsigned char)(a.r + (b.r - a.r) * t),
        (unsigned char)(a.g + (b.g - a.g) * t),
        (unsigned char)(a.b + (b.b - a.b) * t),
        (unsigned char)(a.a + (b.a - a.a) * t)
    };
}

static Color GetNoteColor(int channel, bool isBlackKey) {
    Color c = GetChannelColor(channel);
    if (!isBlackKey) return c;
    // 黑键采用高饱和度深宝石色调，保留色相微偏移以彻底消除发灰感
    Vector3 hsv = ColorToHSV(c);
    float hue = fmodf(hsv.x + 12.0f, 360.0f);
    float sat = fminf(1.0f, hsv.y * 1.15f + 0.08f);
    float val = hsv.z * 0.68f;
    Color jewel = ColorFromHSV(hue, sat, val);
    jewel.a = c.a;
    return jewel;
}

typedef struct {
    Color glowCol;
    Color bodyTop;
    Color bodyBottom;
    Color rimCol;
    Color wickTop;
    Color wickBottom;
    Color capCol;
} CrystalBarColors;

static CrystalBarColors ComputeCrystalColors(int channel, bool isBlack, float velocity, bool hitting) {
    float vel = fmaxf(0.0f, fminf(1.0f, velocity));
    float velBoost = 0.78f + 0.22f * vel;
    Color base = GetNoteColor(channel, isBlack);
    Vector3 hsv = ColorToHSV(base);

    // 顶部：色相微偏移 + 半透明深邃玻璃尾端
    float topHue = fmodf(hsv.x + (isBlack ? 30.0f : 22.0f), 360.0f);
    float topSat = fminf(1.0f, hsv.y * 1.10f + 0.05f);
    float topVal = hsv.z * (isBlack ? 0.52f : 0.62f);
    Color bodyTop = ColorFromHSV(topHue, topSat, topVal);
    bodyTop.a = (unsigned char)fminf(220.0f, ((isBlack ? 165.0f : 152.0f) + (hitting ? 28.0f : 0.0f)) * velBoost);

    // 底部：反向微偏移 + 亮白折射质感
    float botHue = fmodf(hsv.x + 360.0f - 6.0f, 360.0f);
    float botSat = hsv.y * (isBlack ? 0.85f : 0.78f);
    float botVal = fminf(1.0f, hsv.z * (isBlack ? 1.05f : 1.08f) + (hitting ? 0.14f : 0.06f));
    Color bodyBotRaw = ColorFromHSV(botHue, botSat, botVal);
    Color bodyBottom = LerpColor(bodyBotRaw, WHITE, hitting ? 0.32f : 0.16f);
    bodyBottom.a = (unsigned char)fminf(255.0f, (228.0f + (hitting ? 27.0f : 0.0f)) * velBoost);

    // 外发光晕（常规 Alpha ≈ 35，撞击时增亮）
    Color glow = ColorFromHSV(hsv.x, fminf(1.0f, hsv.y * 0.95f), fminf(1.0f, hsv.z * 1.12f));
    glow.a = (unsigned char)fminf(85.0f, (hitting ? 62.0f : 35.0f) * velBoost);

    // 切面反光描边
    Color rim = LerpColor(base, WHITE, hitting ? 0.68f : 0.44f);
    rim.a = (unsigned char)fminf(240.0f, (hitting ? 185.0f : (isBlack ? 115.0f : 98.0f)) * velBoost);

    // 顶层中央渐隐灯芯 & 底部纯白起音亮斑端盖
    Color wickTop = Fade(WHITE, 0.04f);
    Color wickBottom = Fade(WHITE, fminf(1.0f, (hitting ? 0.88f : (isBlack ? 0.56f : 0.66f)) * velBoost));
    Color capCol = Fade(WHITE, fminf(1.0f, (hitting ? 0.98f : (isBlack ? 0.76f : 0.86f)) * velBoost));

    return (CrystalBarColors){ glow, bodyTop, bodyBottom, rim, wickTop, wickBottom, capCol };
}

static void DrawRectangleRoundedGradientV(Rectangle rec, float radius, int segments, Color topColor, Color bottomColor) {
    if (rec.width <= 0.0f || rec.height <= 0.0f) return;
    if (segments < 1) segments = 1;
    if (segments > 8) segments = 8;

    float r = fminf(radius, fminf(rec.width * 0.5f, rec.height * 0.5f));
    if (r < 0.5f) {
        rlCheckRenderBatchLimit(6);
        rlSetTexture(0);
        rlBegin(RL_TRIANGLES);
        rlColor4ub(topColor.r, topColor.g, topColor.b, topColor.a);
        rlVertex2f(rec.x, rec.y);
        rlColor4ub(bottomColor.r, bottomColor.g, bottomColor.b, bottomColor.a);
        rlVertex2f(rec.x, rec.y + rec.height);
        rlVertex2f(rec.x + rec.width, rec.y + rec.height);

        rlColor4ub(topColor.r, topColor.g, topColor.b, topColor.a);
        rlVertex2f(rec.x, rec.y);
        rlColor4ub(bottomColor.r, bottomColor.g, bottomColor.b, bottomColor.a);
        rlVertex2f(rec.x + rec.width, rec.y + rec.height);
        rlColor4ub(topColor.r, topColor.g, topColor.b, topColor.a);
        rlVertex2f(rec.x + rec.width, rec.y);
        rlEnd();
        return;
    }

    Vector2 pts[64];
    int n = 0;
    const Vector2 centers[4] = {
        { rec.x + rec.width - r, rec.y + rec.height - r }, // 右下 0 -> 90
        { rec.x + r,             rec.y + rec.height - r }, // 左下 90 -> 180
        { rec.x + r,             rec.y + r },              // 左上 180 -> 270
        { rec.x + rec.width - r, rec.y + r }               // 右上 270 -> 360
    };
    const float startAngles[4] = { 0.0f, 90.0f, 180.0f, 270.0f };

    for (int corner = 0; corner < 4; corner++) {
        for (int s = 0; s <= segments; s++) {
            float deg = startAngles[corner] + (90.0f * (float)s / (float)segments);
            float rad = deg * DEG2RAD;
            pts[n++] = (Vector2){
                centers[corner].x + cosf(rad) * r,
                centers[corner].y + sinf(rad) * r
            };
        }
    }

    Vector2 center = { rec.x + rec.width * 0.5f, rec.y + rec.height * 0.5f };
    Color cMid = LerpColor(topColor, bottomColor, 0.5f);

    rlCheckRenderBatchLimit(n * 3);
    rlSetTexture(0);
    rlBegin(RL_TRIANGLES);
    for (int i = 0; i < n; i++) {
        Vector2 p1 = pts[(i + 1) % n];
        Vector2 p2 = pts[i];
        float t1 = (p1.y - rec.y) / rec.height;
        float t2 = (p2.y - rec.y) / rec.height;
        Color c1 = LerpColor(topColor, bottomColor, t1);
        Color c2 = LerpColor(topColor, bottomColor, t2);

        rlColor4ub(cMid.r, cMid.g, cMid.b, cMid.a);
        rlVertex2f(center.x, center.y);
        rlColor4ub(c1.r, c1.g, c1.b, c1.a);
        rlVertex2f(p1.x, p1.y);
        rlColor4ub(c2.r, c2.g, c2.b, c2.a);
        rlVertex2f(p2.x, p2.y);
    }
    rlEnd();
}

static void DrawCrystalBarGlow(Rectangle rect, bool isBlack, const CrystalBarColors* cc, bool hitting) {
    float pad = (isBlack ? 3.0f : 4.0f) + (hitting ? 1.5f : 0.0f);
    Rectangle outer = { rect.x - pad, rect.y - pad, rect.width + pad * 2.0f, rect.height + pad * 2.0f };
    float minSide = fminf(outer.width, outer.height);
    float outerRound = (minSide > 1.0f) ? fminf(0.45f, 12.0f / minSide) : 0.2f;
    DrawRectangleRounded(outer, outerRound, 5, cc->glowCol);

    if (hitting) {
        float innerPad = pad * 0.45f;
        Rectangle inner = { rect.x - innerPad, rect.y - innerPad, rect.width + innerPad * 2.0f, rect.height + innerPad * 2.0f };
        float innerMin = fminf(inner.width, inner.height);
        float innerRound = (innerMin > 1.0f) ? fminf(0.45f, 9.0f / innerMin) : 0.2f;
        DrawRectangleRounded(inner, innerRound, 4, Fade(cc->glowCol, 0.55f));
    }
}

static void DrawCrystalBarBodyAndTop(Rectangle rect, bool isBlack, const CrystalBarColors* cc, bool hitting) {
    float minSide = fminf(rect.width, rect.height);
    if (minSide <= 0.5f) return;

    float radius = fminf(5.0f, minSide * 0.45f);
    float roundness = fminf(1.0f, (2.0f * radius) / minSide);

    // 中层：纵向双色色相微偏移玻璃主体 + 1px 高亮切面反光描边
    DrawRectangleRoundedGradientV(rect, radius, 5, cc->bodyTop, cc->bodyBottom);
    DrawRectangleRoundedLinesEx(rect, roundness, 5, 1.0f, cc->rimCol);

    // 顶层 1：正中央白色渐变灯芯（底部亮、顶部渐隐）
    if (rect.height >= 7.0f && rect.width >= 6.0f) {
        float wickW = isBlack ? fmaxf(2.0f, rect.width * 0.22f) : fmaxf(2.5f, rect.width * 0.28f);
        float wickH = rect.height - 5.0f;
        if (wickH >= 3.0f) {
            Rectangle wickRect = {
                rect.x + (rect.width - wickW) * 0.5f,
                rect.y + 2.0f,
                wickW,
                wickH
            };
            DrawRectangleRoundedGradientV(wickRect, wickW * 0.5f, 4, cc->wickTop, cc->wickBottom);
        }
    }

    // 顶层 2：底部 4~6px 纯白高亮起音圆角端盖
    float capH = fminf(hitting ? 6.0f : 5.0f, fmaxf(2.0f, rect.height * 0.45f));
    if (rect.width >= 4.0f) {
        Rectangle capRect = {
            rect.x + 1.0f,
            rect.y + rect.height - capH - 0.5f,
            rect.width - 2.0f,
            capH
        };
        DrawRectangleRoundedGradientV(capRect, fminf(3.0f, capH * 0.5f), 4, Fade(cc->capCol, 0.45f), cc->capCol);
    }

    if (hitting && rect.width >= 4.0f) {
        Rectangle contact = { rect.x + 1.5f, rect.y + rect.height - 2.0f, rect.width - 3.0f, 2.0f };
        DrawRectangleRounded(contact, 0.5f, 3, Fade(WHITE, 0.92f));
    }
}

static void DrawMutedCrystalGhost(Rectangle rect, int channel, bool isBlack) {
    float minSide = fminf(rect.width, rect.height);
    if (minSide <= 0.5f) return;
    Color base = GetNoteColor(channel, isBlack);
    Color topG = { (unsigned char)(base.r * 0.35f), (unsigned char)(base.g * 0.35f), (unsigned char)(base.b * 0.35f), 22 };
    Color botG = { (unsigned char)(base.r * 0.42f), (unsigned char)(base.g * 0.42f), (unsigned char)(base.b * 0.42f), 44 };
    float radius = fminf(4.5f, minSide * 0.45f);
    float roundness = fminf(1.0f, (2.0f * radius) / minSide);
    DrawRectangleRoundedGradientV(rect, radius, 4, topG, botG);
    DrawRectangleRoundedLinesEx(rect, roundness, 4, 1.0f, Fade(WHITE, 0.08f));
}

static bool IsChannelAudible(const AppContext* ctx, int ch) {
    if (ch < 0 || ch >= MAX_CHANNELS) return false;
    bool anySolo = false;
    for (int i = 0; i < MAX_CHANNELS; i++) {
        if (ctx->channels[i].solo) {
            anySolo = true;
            break;
        }
    }
    if (anySolo) return ctx->channels[ch].solo && !ctx->channels[ch].muted;
    return !ctx->channels[ch].muted;
}

static void ApplyChannelEffectivePreset(AppContext* ctx, int ch) {
    if (!ctx->soundFont || ch < 0 || ch >= MAX_CHANNELS) return;
    if (ctx->channels[ch].locked && ctx->presetCount > 0) {
        int idx = ctx->channels[ch].lockedPresetIdx;
        if (idx < 0) idx = 0;
        if (idx >= ctx->presetCount) idx = ctx->presetCount - 1;
        tsf_channel_set_presetindex(ctx->soundFont, ch, idx);
    } else if (ctx->globalLockEnabled && ch != 9 && ctx->presetCount > 0) {
        int idx = ctx->globalLockedPresetIdx;
        if (idx < 0) idx = 0;
        if (idx >= ctx->presetCount) idx = ctx->presetCount - 1;
        tsf_channel_set_presetindex(ctx->soundFont, ch, idx);
    } else {
        tsf_channel_set_presetnumber(ctx->soundFont, ch, ctx->channels[ch].midiProgram, (ch == 9));
    }
}

static void ApplyAllChannelPresets(AppContext* ctx) {
    for (int ch = 0; ch < MAX_CHANNELS; ch++) {
        ApplyChannelEffectivePreset(ctx, ch);
    }
}

static void SilenceMutedChannels(AppContext* ctx) {
    if (!ctx->soundFont) return;
    for (int ch = 0; ch < MAX_CHANNELS; ch++) {
        if (!IsChannelAudible(ctx, ch)) {
            tsf_channel_note_off_all(ctx->soundFont, ch);
            for (int k = 0; k < MAX_KEYS; k++) {
                if (ctx->keyChannel[k] == ch) {
                    ctx->keyPressed[k] = false;
                }
            }
        }
    }
}

static int GetChannelDisplayPresetIdx(const AppContext* ctx, int ch) {
    if (!ctx->soundFont || ctx->presetCount <= 0 || ch < 0 || ch >= MAX_CHANNELS) return 0;
    int idx = tsf_channel_get_preset_index(ctx->soundFont, ch);
    if (idx < 0) idx = 0;
    if (idx >= ctx->presetCount) idx = ctx->presetCount - 1;
    return idx;
}

static int GetMousePreviewPresetIndex(const AppContext* ctx) {
    if (ctx->presetCount <= 0) return 0;
    if (ctx->selectedChannel < 0) {
        return ctx->globalLockEnabled ? ctx->globalLockedPresetIdx : GetChannelDisplayPresetIdx(ctx, 0);
    }
    int ch = ctx->selectedChannel;
    if (ctx->channels[ch].locked) return ctx->channels[ch].lockedPresetIdx;
    if (ctx->globalLockEnabled && ch != 9) return ctx->globalLockedPresetIdx;
    return GetChannelDisplayPresetIdx(ctx, ch);
}

static bool ContainsCaseInsensitive(const char* haystack, const char* needle) {
    if (!needle || !needle[0]) return true;
    if (!haystack) return false;
    for (const char* h = haystack; *h; h++) {
        const char* hIt = h;
        const char* nIt = needle;
        while (*hIt && *nIt && tolower((unsigned char)*hIt) == tolower((unsigned char)*nIt)) {
            hIt++;
            nIt++;
        }
        if (*nIt == '\0') return true;
    }
    return false;
}

static const char* GetPresetNameSafe(const AppContext* ctx, int presetIdx) {
    if (!ctx->soundFont || presetIdx < 0 || presetIdx >= ctx->presetCount) return "Unknown";
    const char* name = tsf_get_presetname(ctx->soundFont, presetIdx);
    return (name && name[0]) ? name : "Unnamed Preset";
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

static void FreeSongNotesAndBeats(AppContext* ctx) {
    free(ctx->songNotes);
    ctx->songNotes = NULL;
    ctx->songNoteCount = 0;
    ctx->songNoteCap = 0;

    free(ctx->beatLines);
    ctx->beatLines = NULL;
    ctx->beatLineCount = 0;
    ctx->beatLineCap = 0;
}

static bool AppendSongNote(AppContext* ctx, SongNote note) {
    if (ctx->songNoteCount >= ctx->songNoteCap) {
        int newCap = (ctx->songNoteCap == 0) ? 1024 : ctx->songNoteCap * 2;
        SongNote* grown = (SongNote*)realloc(ctx->songNotes, (size_t)newCap * sizeof(SongNote));
        if (!grown) return false;
        ctx->songNotes = grown;
        ctx->songNoteCap = newCap;
    }
    ctx->songNotes[ctx->songNoteCount++] = note;
    return true;
}

static bool AppendBeatLine(AppContext* ctx, BeatLine beat) {
    if (ctx->beatLineCount >= ctx->beatLineCap) {
        int newCap = (ctx->beatLineCap == 0) ? 256 : ctx->beatLineCap * 2;
        BeatLine* grown = (BeatLine*)realloc(ctx->beatLines, (size_t)newCap * sizeof(BeatLine));
        if (!grown) return false;
        ctx->beatLines = grown;
        ctx->beatLineCap = newCap;
    }
    ctx->beatLines[ctx->beatLineCount++] = beat;
    return true;
}

static void ParseSongNotesAndBeats(AppContext* ctx) {
    FreeSongNotesAndBeats(ctx);
    for (int ch = 0; ch < MAX_CHANNELS; ch++) {
        ctx->channels[ch].usedInMidi = false;
    }
    if (!ctx->midiRoot) return;

    int openNote[MAX_CHANNELS][MAX_KEYS];
    for (int c = 0; c < MAX_CHANNELS; c++) {
        for (int k = 0; k < MAX_KEYS; k++) openNote[c][k] = -1;
    }

    typedef struct { double timeMsec; double beatMsec; } TempoSeg;
    TempoSeg* tempos = NULL;
    int tempoCount = 0, tempoCap = 0;

    // 默认 120 BPM（500 ms/拍）
    tempos = (TempoSeg*)malloc(16 * sizeof(TempoSeg));
    if (tempos) {
        tempoCap = 16;
        tempos[tempoCount++] = (TempoSeg){ 0.0, 500.0 };
    }

    for (tml_message* m = ctx->midiRoot; m != NULL; m = m->next) {
        int ch = m->channel & 0x0F;
        int key = ((unsigned char)m->key) & 0x7F;
        int vel = ((unsigned char)m->velocity) & 0x7F;

        if (m->type == TML_SET_TEMPO && tempos) {
            int usPerBeat = tml_get_tempo_value(m);
            double beatMs = (usPerBeat > 0) ? (usPerBeat / 1000.0) : 500.0;
            if (beatMs < 150.0) beatMs = 150.0;
            if (beatMs > 2000.0) beatMs = 2000.0;
            if (tempoCount > 0 && fabs(tempos[tempoCount - 1].timeMsec - (double)m->time) < 1.0) {
                tempos[tempoCount - 1].beatMsec = beatMs;
            } else {
                if (tempoCount >= tempoCap) {
                    int newCap = tempoCap * 2;
                    TempoSeg* grown = (TempoSeg*)realloc(tempos, (size_t)newCap * sizeof(TempoSeg));
                    if (grown) { tempos = grown; tempoCap = newCap; }
                }
                if (tempoCount < tempoCap) {
                    tempos[tempoCount++] = (TempoSeg){ (double)m->time, beatMs };
                }
            }
        } else if (m->type == TML_NOTE_ON && vel > 0) {
            ctx->channels[ch].usedInMidi = true;
            if (ch != 9) {
                int prevIdx = openNote[ch][key];
                if (prevIdx != -1) {
                    double endT = (double)m->time;
                    if (endT < ctx->songNotes[prevIdx].startMsec + 30.0) {
                        endT = ctx->songNotes[prevIdx].startMsec + 30.0;
                    }
                    ctx->songNotes[prevIdx].endMsec = endT;
                }
                SongNote note = {
                    .startMsec = (double)m->time,
                    .endMsec   = (double)m->time + 120.0,
                    .key       = key,
                    .channel   = ch,
                    .velocity  = vel / 127.0f,
                    .triggered = false
                };
                if (AppendSongNote(ctx, note)) {
                    openNote[ch][key] = ctx->songNoteCount - 1;
                }
            }
        } else if (m->type == TML_NOTE_OFF || (m->type == TML_NOTE_ON && vel == 0)) {
            if (ch != 9 && openNote[ch][key] != -1) {
                int idx = openNote[ch][key];
                double endT = (double)m->time;
                if (endT < ctx->songNotes[idx].startMsec + 30.0) {
                    endT = ctx->songNotes[idx].startMsec + 30.0;
                }
                ctx->songNotes[idx].endMsec = endT;
                openNote[ch][key] = -1;
            }
        }
    }

    for (int c = 0; c < MAX_CHANNELS; c++) {
        for (int k = 0; k < MAX_KEYS; k++) {
            int idx = openNote[c][k];
            if (idx != -1) {
                double endT = ctx->totalMsec;
                if (endT < ctx->songNotes[idx].startMsec + 30.0) {
                    endT = ctx->songNotes[idx].startMsec + 30.0;
                }
                ctx->songNotes[idx].endMsec = endT;
            }
        }
    }

    // 生成节拍与小节参考横线（含尾部 lookahead 缓冲区间）
    if (tempos && tempoCount > 0) {
        double maxTime = ctx->totalMsec + MAX_LOOKAHEAD_MSEC;
        double curT = 0.0;
        int beatIdx = 0;
        int segIdx = 0;
        while (curT <= maxTime && ctx->beatLineCount < 32768) {
            while (segIdx + 1 < tempoCount && curT >= tempos[segIdx + 1].timeMsec) {
                segIdx++;
            }
            AppendBeatLine(ctx, (BeatLine){ curT, (beatIdx % 4) == 0 });
            curT += tempos[segIdx].beatMsec;
            beatIdx++;
        }
    }
    free(tempos);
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

    for (int ch = 0; ch < MAX_CHANNELS; ch++) {
        ctx->channels[ch].midiProgram = 0;
        tsf_channel_set_bank(ctx->soundFont, ch, (ch == 9) ? 128 : 0);
        tsf_channel_set_volume(ctx->soundFont, ch, 1.0f);
        tsf_channel_set_pan(ctx->soundFont, ch, 0.5f);
        tsf_channel_set_pitchwheel(ctx->soundFont, ch, 8192);
        tsf_channel_set_sustain(ctx->soundFont, ch, 0);
    }

    tml_message* msg = ctx->midiRoot;
    while (msg && msg->time < targetMsec) {
        int ch = msg->channel & 0x0F;
        if (msg->type == TML_PROGRAM_CHANGE) {
            ctx->channels[ch].midiProgram = ((unsigned char)msg->program) & 0x7F;
            ApplyChannelEffectivePreset(ctx, ch);
        } else if (msg->type == TML_CONTROL_CHANGE) {
            int ctrl = ((unsigned char)msg->control) & 0x7F;
            int val = ((unsigned char)msg->control_value) & 0x7F;
            tsf_channel_midi_control(ctx->soundFont, ch, ctrl, val);
        } else if (msg->type == TML_PITCH_BEND) {
            tsf_channel_set_pitchwheel(ctx->soundFont, ch, msg->pitch_bend);
        }
        msg = msg->next;
    }

    ApplyAllChannelPresets(ctx);

    for (int i = 0; i < ctx->songNoteCount; i++) {
        ctx->songNotes[i].triggered = (ctx->songNotes[i].startMsec < targetMsec);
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
    tsf_set_max_voices(ctx->soundFont, 256);
    tsf_set_output(ctx->soundFont, TSF_STEREO_INTERLEAVED, SAMPLE_RATE, 0.0f);
    tsf_set_volume(ctx->soundFont, ctx->masterVolume);

    // 预初始化全部 16 个通道并重置所有音色锁定（新 SF2 预设编号可能完全不同）
    ctx->globalLockEnabled = false;
    ctx->globalLockedPresetIdx = 0;
    ctx->searchQuery[0] = '\0';
    ctx->searchLen = 0;
    ctx->presetScrollY = 0.0f;
    for (int ch = 0; ch < MAX_CHANNELS; ch++) {
        ctx->channels[ch].locked = false;
        ctx->channels[ch].lockedPresetIdx = 0;
        tsf_channel_set_presetnumber(ctx->soundFont, ch, 0, (ch == 9));
    }
    tsf_channel_set_bank_preset(ctx->soundFont, 9, 128, 0);
    ctx->presetCount = tsf_get_presetcount(ctx->soundFont);

    CopySafeFileName(ctx->currentSf2Name, sizeof(ctx->currentSf2Name), path);
    if (ctx->midiRoot) {
        SeekMidiTo(ctx, ctx->currentMsec);
    } else {
        ctx->isSeeking = false;
    }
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

    // 切歌时保留已设置的音色锁定与静音/独奏状态，并重新预解析音符与节拍
    ParseSongNotesAndBeats(ctx);
    CopySafeFileName(ctx->currentMidName, sizeof(ctx->currentMidName), path);
    strncpy(ctx->currentMidPath, path, sizeof(ctx->currentMidPath) - 1);
    ctx->currentMidPath[sizeof(ctx->currentMidPath) - 1] = '\0';
    SeekMidiTo(ctx, 0.0);
    ctx->isPaused = false;
    ctx->isSeeking = false;
    return true;
}

static bool IsMidiFilePath(const char* path) {
    return IsFileExtension(path, ".mid") || IsFileExtension(path, ".midi");
}

static void CopySafePath(char* dst, size_t dstSize, const char* src) {
    if (!dst || dstSize == 0) return;
    if (!src) {
        dst[0] = '\0';
        return;
    }
    strncpy(dst, src, dstSize - 1);
    dst[dstSize - 1] = '\0';
}

static int CompareStrCaseInsensitive(const char* a, const char* b) {
    while (*a && *b) {
        int ca = tolower((unsigned char)*a);
        int cb = tolower((unsigned char)*b);
        if (ca != cb) return ca - cb;
        a++;
        b++;
    }
    return tolower((unsigned char)*a) - tolower((unsigned char)*b);
}

static bool PathsEqual(const char* a, const char* b) {
    if (!a || !b) return false;
    while (*a && *b) {
        char ca = (*a == '\\') ? '/' : *a;
        char cb = (*b == '\\') ? '/' : *b;
#ifdef _WIN32
        ca = (char)tolower((unsigned char)ca);
        cb = (char)tolower((unsigned char)cb);
#endif
        if (ca != cb) return false;
        a++;
        b++;
    }
    return (*a == '\0' && *b == '\0');
}

static void FreePlaylist(AppContext* ctx) {
    free(ctx->playlist);
    ctx->playlist = NULL;
    ctx->playlistCount = 0;
    ctx->playlistCap = 0;
    ctx->playlistIndex = -1;
}

static void FreeBrowserEntries(AppContext* ctx) {
    free(ctx->browserEntries);
    ctx->browserEntries = NULL;
    ctx->browserEntryCount = 0;
    ctx->browserEntryCap = 0;
}

static int ComparePlaylistEntry(const void* pa, const void* pb) {
    const PlaylistEntry* a = (const PlaylistEntry*)pa;
    const PlaylistEntry* b = (const PlaylistEntry*)pb;
    int cmp = CompareStrCaseInsensitive(a->name, b->name);
    if (cmp != 0) return cmp;
    return CompareStrCaseInsensitive(a->path, b->path);
}

static int CompareBrowseEntry(const void* pa, const void* pb) {
    const BrowseEntry* a = (const BrowseEntry*)pa;
    const BrowseEntry* b = (const BrowseEntry*)pb;
    if (a->kind != b->kind) return (int)a->kind - (int)b->kind;
    return CompareStrCaseInsensitive(a->name, b->name);
}

static int PlaylistFindPath(const AppContext* ctx, const char* path) {
    for (int i = 0; i < ctx->playlistCount; i++) {
        if (PathsEqual(ctx->playlist[i].path, path)) return i;
    }
    return -1;
}

static int PlaylistAppendEntry(AppContext* ctx, const char* path) {
    int existing = PlaylistFindPath(ctx, path);
    if (existing != -1) return existing;

    if (ctx->playlistCount >= ctx->playlistCap) {
        int newCap = (ctx->playlistCap == 0) ? 32 : ctx->playlistCap * 2;
        PlaylistEntry* grown = (PlaylistEntry*)realloc(ctx->playlist, (size_t)newCap * sizeof(PlaylistEntry));
        if (!grown) return -1;
        ctx->playlist = grown;
        ctx->playlistCap = newCap;
    }

    PlaylistEntry* e = &ctx->playlist[ctx->playlistCount];
    CopySafePath(e->path, sizeof(e->path), path);
    CopySafeFileName(e->name, sizeof(e->name), path);
    return ctx->playlistCount++;
}

static void PlaylistEnsureVisible(AppContext* ctx, int idx) {
    if (idx < 0 || idx >= ctx->playlistCount) return;
    const float rowH = 26.0f;
    const float viewH = 380.0f;
    float topY = idx * rowH;
    float botY = topY + rowH;
    if (topY < ctx->playlistScrollY) ctx->playlistScrollY = topY;
    if (botY > ctx->playlistScrollY + viewH) ctx->playlistScrollY = botY - viewH;
}

static bool PlaylistPlayIndex(AppContext* ctx, int idx) {
    if (idx < 0 || idx >= ctx->playlistCount) return false;
    if (!LoadMidiFile(ctx, ctx->playlist[idx].path)) return false;
    ctx->playlistIndex = idx;
    PlaylistEnsureVisible(ctx, idx);
    return true;
}

static bool PlaylistAddFile(AppContext* ctx, const char* path, bool playNow) {
    if (!path || !FileExists(path)) return false;
    int idx = PlaylistAppendEntry(ctx, path);
    if (idx < 0) return false;
    if (playNow) return PlaylistPlayIndex(ctx, idx);
    return true;
}

static bool PlaylistLoadFolder(AppContext* ctx, const char* dirPath, bool recursive) {
    if (!dirPath || !DirectoryExists(dirPath)) return false;

    FilePathList files = LoadDirectoryFilesEx(dirPath, NULL, recursive);
    PlaylistEntry* tmp = NULL;
    int count = 0, cap = 0;

    for (unsigned int i = 0; i < files.count; i++) {
        const char* p = files.paths[i];
        if (!IsPathFile(p) || !IsMidiFilePath(p)) continue;

        bool dup = false;
        for (int j = 0; j < count; j++) {
            if (PathsEqual(tmp[j].path, p)) { dup = true; break; }
        }
        if (dup) continue;

        if (count >= cap) {
            int newCap = (cap == 0) ? 32 : cap * 2;
            PlaylistEntry* grown = (PlaylistEntry*)realloc(tmp, (size_t)newCap * sizeof(PlaylistEntry));
            if (!grown) break;
            tmp = grown;
            cap = newCap;
        }
        CopySafePath(tmp[count].path, sizeof(tmp[count].path), p);
        CopySafeFileName(tmp[count].name, sizeof(tmp[count].name), p);
        count++;
    }
    UnloadDirectoryFiles(files);

    if (count == 0) {
        free(tmp);
        return false;
    }

    qsort(tmp, (size_t)count, sizeof(PlaylistEntry), ComparePlaylistEntry);
    free(ctx->playlist);
    ctx->playlist = tmp;
    ctx->playlistCount = count;
    ctx->playlistCap = cap;
    ctx->playlistIndex = -1;
    ctx->playlistScrollY = 0.0f;

    for (int i = 0; i < count; i++) {
        if (PlaylistPlayIndex(ctx, i)) return true;
    }
    return false;
}

static void PlaylistClear(AppContext* ctx) {
    ctx->playlistCount = 0;
    ctx->playlistIndex = -1;
    ctx->playlistScrollY = 0.0f;
}

static void PlaylistRemoveAt(AppContext* ctx, int idx) {
    if (idx < 0 || idx >= ctx->playlistCount) return;
    bool removingCurrent = (idx == ctx->playlistIndex);
    for (int i = idx; i < ctx->playlistCount - 1; i++) {
        ctx->playlist[i] = ctx->playlist[i + 1];
    }
    ctx->playlistCount--;

    if (ctx->playlistCount == 0) {
        ctx->playlistIndex = -1;
        ctx->playlistScrollY = 0.0f;
        return;
    }
    if (removingCurrent) {
        int nextIdx = (idx < ctx->playlistCount) ? idx : 0;
        PlaylistPlayIndex(ctx, nextIdx);
    } else if (idx < ctx->playlistIndex) {
        ctx->playlistIndex--;
    }
}

static void PlaylistStepTrack(AppContext* ctx, int delta, bool isAutoEnd) {
    if (ctx->playlistCount <= 0) {
        if (isAutoEnd) SeekMidiTo(ctx, 0.0);
        return;
    }
    if (isAutoEnd && ctx->playMode == PLAY_SINGLE_LOOP) {
        SeekMidiTo(ctx, 0.0);
        return;
    }
    if (ctx->playlistCount == 1) {
        if (PlaylistPlayIndex(ctx, 0)) return;
        SeekMidiTo(ctx, 0.0);
        return;
    }

    int cur = ctx->playlistIndex;
    if (cur < 0 || cur >= ctx->playlistCount) cur = 0;

    int nextIdx = cur;
    if (ctx->playMode == PLAY_SHUFFLE && delta > 0) {
        int r = GetRandomValue(0, ctx->playlistCount - 2);
        nextIdx = (r >= cur) ? (r + 1) : r;
    } else {
        nextIdx = (cur + delta + ctx->playlistCount) % ctx->playlistCount;
    }

    if (!PlaylistPlayIndex(ctx, nextIdx)) {
        SeekMidiTo(ctx, 0.0);
    }
}

static void CyclePlayMode(AppContext* ctx) {
    ctx->playMode = (PlayMode)(((int)ctx->playMode + 1) % 3);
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
            int key = ((unsigned char)msg->key) & 0x7F;
            int ch = msg->channel & 0x0F;

            switch (msg->type) {
                case TML_PROGRAM_CHANGE: {
                    int prog = ((unsigned char)msg->program) & 0x7F;
                    ctx->channels[ch].midiProgram = prog;
                    ApplyChannelEffectivePreset(ctx, ch);
                    break;
                }
                case TML_NOTE_ON: {
                    int rawVel = ((unsigned char)msg->velocity) & 0x7F;
                    if (rawVel > 0) {
                        if (IsChannelAudible(ctx, ch)) {
                            float vel = rawVel / 127.0f;
                            tsf_channel_note_on(ctx->soundFont, ch, key, vel);
                            ctx->channelActivity[ch] = 1.0f;
                            if (ch != 9 && key >= 0 && key < MAX_KEYS) {
                                ctx->keyPressed[key] = true;
                                ctx->keyChannel[key] = ch;
                                ctx->keyGlow[key] = vel;
                            }
                        }
                    } else {
                        tsf_channel_note_off(ctx->soundFont, ch, key);
                        if (ch != 9 && key >= 0 && key < MAX_KEYS && ctx->keyChannel[key] == ch) {
                            ctx->keyPressed[key] = false;
                        }
                    }
                    break;
                }
                case TML_NOTE_OFF:
                    tsf_channel_note_off(ctx->soundFont, ch, key);
                    if (ch != 9 && key >= 0 && key < MAX_KEYS && ctx->keyChannel[key] == ch) {
                        ctx->keyPressed[key] = false;
                    }
                    break;
                case TML_PITCH_BEND:
                    tsf_channel_set_pitchwheel(ctx->soundFont, ch, msg->pitch_bend);
                    break;
                case TML_CONTROL_CHANGE: {
                    int ctrl = ((unsigned char)msg->control) & 0x7F;
                    int val = ((unsigned char)msg->control_value) & 0x7F;
                    tsf_channel_midi_control(ctx->soundFont, ch, ctrl, val);
                    break;
                }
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

static bool InitAppContext(AppContext* ctx, const char* sf2Path, int midiArgCount, char** midiArgs) {
    memset(ctx, 0, sizeof(AppContext));
    ctx->masterVolume = 1.0f;
    ctx->playbackSpeed = 1.0f;
    ctx->playMode = PLAY_LIST_LOOP;
    ctx->playlistIndex = -1;
    ctx->mouseLastKey = -1;
    ctx->mousePlayPresetIdx = -1;
    ctx->totalMsec = 1.0;
    ctx->viewMode = VIEW_FALLING;
    ctx->lookaheadMsec = DEFAULT_LOOKAHEAD_MSEC;
    ctx->selectedChannel = 0;
    ctx->hoveredHudChannel = -1;

    CalculateKeyboardLayout(&ctx->layout);

    if (!LoadSoundFontFile(ctx, sf2Path)) {
        TraceLog(LOG_ERROR, "Failed to load SoundFont: %s", sf2Path);
        return false;
    }

    if (midiArgCount <= 0) {
        if (!PlaylistAddFile(ctx, "LightningStrikes.mid", true)) {
            TraceLog(LOG_ERROR, "Failed to load MIDI: LightningStrikes.mid");
            tsf_close(ctx->soundFont);
            return false;
        }
    } else {
        for (int i = 0; i < midiArgCount; i++) {
            const char* arg = midiArgs[i];
            if (DirectoryExists(arg)) {
                PlaylistLoadFolder(ctx, arg, false);
            } else if (IsMidiFilePath(arg)) {
                PlaylistAddFile(ctx, arg, (ctx->midiRoot == NULL));
            }
        }
        if (!ctx->midiRoot) {
            TraceLog(LOG_ERROR, "Failed to load any MIDI from command line arguments");
            FreePlaylist(ctx);
            tsf_close(ctx->soundFont);
            return false;
        }
    }
    return true;
}

static void CleanupAppContext(AppContext* ctx) {
    FreeBrowserEntries(ctx);
    FreePlaylist(ctx);
    FreeSongNotesAndBeats(ctx);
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
        if (DirectoryExists(file)) {
            PlaylistLoadFolder(ctx, file, ctx->browserRecursive);
        } else if (IsMidiFilePath(file)) {
            PlaylistAddFile(ctx, file, true);
        } else if (IsFileExtension(file, ".sf2")) {
            LoadSoundFontFile(ctx, file);
        }
    }
    UnloadDroppedFiles(dropped);
}

static Rectangle GetHudModeButtonRect(void) {
    return (Rectangle){ 346.0f, 7.0f, 94.0f, 22.0f };
}

static Rectangle GetHudTimbreButtonRect(void) {
    return (Rectangle){ 445.0f, 7.0f, 108.0f, 22.0f };
}

static Rectangle GetHudPlaylistButtonRect(void) {
    return (Rectangle){ 558.0f, 7.0f, 108.0f, 22.0f };
}

static Rectangle GetHudOpenButtonRect(void) {
    return (Rectangle){ 671.0f, 7.0f, 72.0f, 22.0f };
}

static Rectangle GetHudPlayModeButtonRect(void) {
    return (Rectangle){ 748.0f, 7.0f, 94.0f, 22.0f };
}

static Rectangle GetHudChannelSwatchRect(int ch) {
    return (Rectangle){ 18.0f + ch * 19.5f, 49.0f, 16.0f, 11.0f };
}

static Rectangle GetPlaylistPanelRect(void) {
    return (Rectangle){ 16.0f, HUD_HEIGHT + 10.0f, 356.0f, 474.0f };
}

static Rectangle GetTimbrePanelRect(void) {
    return (Rectangle){ 536.0f, HUD_HEIGHT + 10.0f, 728.0f, 474.0f };
}

static Rectangle GetFileBrowserRect(void) {
    return (Rectangle){ 240.0f, HUD_HEIGHT + 14.0f, 800.0f, 466.0f };
}

static void RefreshBrowserDirectory(AppContext* ctx) {
    FreeBrowserEntries(ctx);
    ctx->browserFolderMidiCount = 0;
    ctx->browserScrollY = 0.0f;

    if (!ctx->browserDir[0] || !DirectoryExists(ctx->browserDir)) return;

    FilePathList files = LoadDirectoryFiles(ctx->browserDir);
    for (unsigned int i = 0; i < files.count; i++) {
        const char* p = files.paths[i];
        const char* fname = GetFileName(p);
        if (!fname || !fname[0] || strcmp(fname, ".") == 0 || strcmp(fname, "..") == 0) continue;

        BrowseEntryKind kind;
        if (!IsPathFile(p) && DirectoryExists(p)) {
            kind = BROWSE_DIR;
        } else if (IsPathFile(p) && IsMidiFilePath(p)) {
            kind = BROWSE_MID;
            ctx->browserFolderMidiCount++;
        } else if (IsPathFile(p) && IsFileExtension(p, ".sf2")) {
            kind = BROWSE_SF2;
        } else {
            continue;
        }

        if (ctx->browserEntryCount >= ctx->browserEntryCap) {
            int newCap = (ctx->browserEntryCap == 0) ? 64 : ctx->browserEntryCap * 2;
            BrowseEntry* grown = (BrowseEntry*)realloc(ctx->browserEntries, (size_t)newCap * sizeof(BrowseEntry));
            if (!grown) break;
            ctx->browserEntries = grown;
            ctx->browserEntryCap = newCap;
        }

        BrowseEntry* be = &ctx->browserEntries[ctx->browserEntryCount++];
        CopySafePath(be->path, sizeof(be->path), p);
        CopySafeFileName(be->name, sizeof(be->name), p);
        be->kind = kind;
    }
    UnloadDirectoryFiles(files);

    if (ctx->browserEntryCount > 1) {
        qsort(ctx->browserEntries, (size_t)ctx->browserEntryCount, sizeof(BrowseEntry), CompareBrowseEntry);
    }
}

static void OpenFileBrowser(AppContext* ctx) {
#ifdef _WIN32
    ctx->availableDriveCount = 0;
    for (char d = 'A'; d <= 'Z'; d++) {
        if (DirectoryExists(TextFormat("%c:/", d))) {
            ctx->availableDrives[ctx->availableDriveCount++] = d;
        }
    }
#endif

    if (!ctx->browserDir[0] || !DirectoryExists(ctx->browserDir)) {
        char candidate[512] = {0};
        if (ctx->currentMidPath[0]) {
            CopySafePath(candidate, sizeof(candidate), GetDirectoryPath(ctx->currentMidPath));
        }
        if (candidate[0] && DirectoryExists(candidate)) {
            CopySafePath(ctx->browserDir, sizeof(ctx->browserDir), candidate);
        } else if (DirectoryExists("resources")) {
            CopySafePath(ctx->browserDir, sizeof(ctx->browserDir), "resources");
        } else {
            CopySafePath(ctx->browserDir, sizeof(ctx->browserDir), GetWorkingDirectory());
        }
    }

    RefreshBrowserDirectory(ctx);
    ctx->showFileBrowser = true;
    ctx->searchFocused = false;
}

static void UpdateFileBrowser(AppContext* ctx, bool* outConsumedInput) {
    *outConsumedInput = false;
    if (!ctx->showFileBrowser) return;

    *outConsumedInput = true;
    if (IsKeyPressed(KEY_ESCAPE)) {
        ctx->showFileBrowser = false;
        return;
    }

    Rectangle modal = GetFileBrowserRect();
    Vector2 mouse = GetMousePosition();

    Rectangle btnClose = { modal.x + modal.width - 38.0f, modal.y + 9.0f, 26.0f, 24.0f };
    float barY = modal.y + 42.0f;
    Rectangle btnUp = { modal.x + 12.0f, barY, 44.0f, 24.0f };

    float driveStartX = btnUp.x + btnUp.width + 6.0f;
    float driveEndX = driveStartX;
#ifdef _WIN32
    driveEndX += ctx->availableDriveCount * 30.0f;
#endif

    float actionY = barY + 30.0f;
    Rectangle btnSubdirs = { modal.x + 12.0f, actionY, 134.0f, 24.0f };
    Rectangle btnImportFolder = { btnSubdirs.x + btnSubdirs.width + 8.0f, actionY, 182.0f, 24.0f };
    Rectangle listRect = { modal.x + 12.0f, actionY + 32.0f, modal.width - 24.0f,
                           modal.y + modal.height - (actionY + 32.0f) - 26.0f };

    const float rowH = 26.0f;
    if (CheckCollisionPointRec(mouse, listRect)) {
        float wheel = GetMouseWheelMove();
        if (wheel != 0.0f) ctx->browserScrollY -= wheel * 78.0f;
    }
    float maxScroll = fmaxf(0.0f, ctx->browserEntryCount * rowH - listRect.height);
    if (ctx->browserScrollY < 0.0f) ctx->browserScrollY = 0.0f;
    if (ctx->browserScrollY > maxScroll) ctx->browserScrollY = maxScroll;

    if (!IsMouseButtonPressed(MOUSE_LEFT_BUTTON)) return;

    if (!CheckCollisionPointRec(mouse, modal) || CheckCollisionPointRec(mouse, btnClose)) {
        ctx->showFileBrowser = false;
        return;
    }

    if (CheckCollisionPointRec(mouse, btnUp)) {
        char prev[512];
        CopySafePath(prev, sizeof(prev), GetPrevDirectoryPath(ctx->browserDir));
        if (prev[0] && DirectoryExists(prev) && !PathsEqual(prev, ctx->browserDir)) {
            CopySafePath(ctx->browserDir, sizeof(ctx->browserDir), prev);
            RefreshBrowserDirectory(ctx);
        }
        return;
    }

#ifdef _WIN32
    for (int i = 0; i < ctx->availableDriveCount; i++) {
        Rectangle dBtn = { driveStartX + i * 30.0f, barY, 26.0f, 24.0f };
        if (CheckCollisionPointRec(mouse, dBtn)) {
            snprintf(ctx->browserDir, sizeof(ctx->browserDir), "%c:/", ctx->availableDrives[i]);
            RefreshBrowserDirectory(ctx);
            return;
        }
    }
#else
    (void)driveEndX;
#endif

    if (CheckCollisionPointRec(mouse, btnSubdirs)) {
        ctx->browserRecursive = !ctx->browserRecursive;
        return;
    }

    if (CheckCollisionPointRec(mouse, btnImportFolder)) {
        if (PlaylistLoadFolder(ctx, ctx->browserDir, ctx->browserRecursive)) {
            ctx->showFileBrowser = false;
            ctx->showPlaylistPanel = true;
        }
        return;
    }

    if (CheckCollisionPointRec(mouse, listRect)) {
        float relY = mouse.y - listRect.y + ctx->browserScrollY;
        int idx = (int)(relY / rowH);
        if (idx >= 0 && idx < ctx->browserEntryCount) {
            BrowseEntry entry = ctx->browserEntries[idx];
            if (entry.kind == BROWSE_DIR) {
                CopySafePath(ctx->browserDir, sizeof(ctx->browserDir), entry.path);
                RefreshBrowserDirectory(ctx);
            } else if (entry.kind == BROWSE_MID) {
                if (PlaylistAddFile(ctx, entry.path, true)) {
                    ctx->showFileBrowser = false;
                }
            } else if (entry.kind == BROWSE_SF2) {
                if (LoadSoundFontFile(ctx, entry.path)) {
                    ctx->showFileBrowser = false;
                }
            }
        }
    }
}

static void UpdatePlaylistPanel(AppContext* ctx, bool* outMouseInPlaylist) {
    *outMouseInPlaylist = false;
    if (!ctx->showPlaylistPanel) return;

    Rectangle panel = GetPlaylistPanelRect();
    Vector2 mouse = GetMousePosition();
    bool inPanel = CheckCollisionPointRec(mouse, panel);
    *outMouseInPlaylist = inPanel;

    Rectangle btnOpen  = { panel.x + panel.width - 102.0f, panel.y + 9.0f, 60.0f, 24.0f };
    Rectangle btnClose = { panel.x + panel.width - 36.0f,  panel.y + 9.0f, 24.0f, 24.0f };

    float ctrlY = panel.y + 42.0f;
    Rectangle btnPrev  = { panel.x + 12.0f, ctrlY, 32.0f, 24.0f };
    Rectangle btnNext  = { panel.x + 48.0f, ctrlY, 32.0f, 24.0f };
    Rectangle btnMode  = { panel.x + 86.0f, ctrlY, 174.0f, 24.0f };
    Rectangle btnClear = { panel.x + panel.width - 82.0f, ctrlY, 70.0f, 24.0f };

    Rectangle listRect = { panel.x + 12.0f, ctrlY + 32.0f, panel.width - 24.0f,
                           panel.y + panel.height - (ctrlY + 32.0f) - 24.0f };

    const float rowH = 26.0f;
    if (CheckCollisionPointRec(mouse, listRect)) {
        float wheel = GetMouseWheelMove();
        if (wheel != 0.0f) ctx->playlistScrollY -= wheel * 78.0f;
    }
    float maxScroll = fmaxf(0.0f, ctx->playlistCount * rowH - listRect.height);
    if (ctx->playlistScrollY < 0.0f) ctx->playlistScrollY = 0.0f;
    if (ctx->playlistScrollY > maxScroll) ctx->playlistScrollY = maxScroll;

    if (!inPanel || !IsMouseButtonPressed(MOUSE_LEFT_BUTTON)) return;

    if (CheckCollisionPointRec(mouse, btnClose)) {
        ctx->showPlaylistPanel = false;
        return;
    }
    if (CheckCollisionPointRec(mouse, btnOpen)) {
        OpenFileBrowser(ctx);
        return;
    }
    if (CheckCollisionPointRec(mouse, btnPrev)) {
        PlaylistStepTrack(ctx, -1, false);
        return;
    }
    if (CheckCollisionPointRec(mouse, btnNext)) {
        PlaylistStepTrack(ctx, 1, false);
        return;
    }
    if (CheckCollisionPointRec(mouse, btnMode)) {
        CyclePlayMode(ctx);
        return;
    }
    if (CheckCollisionPointRec(mouse, btnClear)) {
        PlaylistClear(ctx);
        return;
    }

    if (CheckCollisionPointRec(mouse, listRect)) {
        float relY = mouse.y - listRect.y + ctx->playlistScrollY;
        int idx = (int)(relY / rowH);
        if (idx >= 0 && idx < ctx->playlistCount) {
            float rowTop = listRect.y + idx * rowH - ctx->playlistScrollY;
            Rectangle btnDel = { listRect.x + listRect.width - 32.0f, rowTop + 3.0f, 22.0f, rowH - 6.0f };
            if (CheckCollisionPointRec(mouse, btnDel)) {
                PlaylistRemoveAt(ctx, idx);
            } else {
                PlaylistPlayIndex(ctx, idx);
            }
        }
    }
}

static void ToggleViewMode(AppContext* ctx) {
    ctx->viewMode = (ctx->viewMode == VIEW_FALLING) ? VIEW_RISING : VIEW_FALLING;
    memset(ctx->bars, 0, sizeof(ctx->bars));
    for (int i = 0; i < ctx->songNoteCount; i++) {
        ctx->songNotes[i].triggered = (ctx->songNotes[i].startMsec < ctx->currentMsec);
    }
}

static void ResetAllTimbreControls(AppContext* ctx) {
    ctx->globalLockEnabled = false;
    ctx->globalLockedPresetIdx = 0;
    for (int ch = 0; ch < MAX_CHANNELS; ch++) {
        ctx->channels[ch].locked = false;
        ctx->channels[ch].lockedPresetIdx = 0;
        ctx->channels[ch].muted = false;
        ctx->channels[ch].solo = false;
    }
    ApplyAllChannelPresets(ctx);
}

static void UpdateTimbrePanel(AppContext* ctx, bool* outMouseInPanel, bool* outEscConsumed) {
    *outMouseInPanel = false;
    *outEscConsumed = false;
    if (!ctx->showTimbrePanel) {
        ctx->searchFocused = false;
        return;
    }

    Rectangle panel = GetTimbrePanelRect();
    Vector2 mouse = GetMousePosition();
    bool inPanel = CheckCollisionPointRec(mouse, panel);
    *outMouseInPanel = inPanel;

    // 关键几何区域
    Rectangle btnResetAll = { panel.x + panel.width - 134.0f, panel.y + 9.0f, 88.0f, 24.0f };
    Rectangle btnClose    = { panel.x + panel.width - 38.0f,  panel.y + 9.0f, 26.0f, 24.0f };

    float leftX = panel.x + 12.0f;
    float leftW = 336.0f;
    float listTop = panel.y + 42.0f;
    Rectangle globalRow = { leftX, listTop, leftW, 26.0f };
    Rectangle globalToggleBtn = { globalRow.x + globalRow.width - 54.0f, globalRow.y + 3.0f, 48.0f, 20.0f };

    float rightX = leftX + leftW + 10.0f;
    float rightW = panel.x + panel.width - rightX - 12.0f;
    Rectangle targetUnlockBtn = { rightX + rightW - 70.0f, listTop + 6.0f, 64.0f, 22.0f };
    Rectangle searchBox = { rightX, listTop + 40.0f, rightW, 30.0f };
    Rectangle searchClearBtn = { searchBox.x + searchBox.width - 36.0f, searchBox.y + 4.0f, 30.0f, 22.0f };
    Rectangle presetListRect = { rightX, searchBox.y + 36.0f, rightW, panel.y + panel.height - (searchBox.y + 36.0f) - 26.0f };

    // 文本搜索框键盘输入处理
    if (ctx->searchFocused) {
        if (IsKeyPressed(KEY_ESCAPE) || IsKeyPressed(KEY_ENTER)) {
            ctx->searchFocused = false;
            *outEscConsumed = true;
        } else {
            int chCode = GetCharPressed();
            bool changed = false;
            while (chCode > 0) {
                if (chCode >= 32 && chCode <= 126 && ctx->searchLen < (int)sizeof(ctx->searchQuery) - 1) {
                    ctx->searchQuery[ctx->searchLen++] = (char)chCode;
                    ctx->searchQuery[ctx->searchLen] = '\0';
                    changed = true;
                }
                chCode = GetCharPressed();
            }
            if ((IsKeyPressed(KEY_BACKSPACE) || IsKeyPressedRepeat(KEY_BACKSPACE)) && ctx->searchLen > 0) {
                ctx->searchQuery[--ctx->searchLen] = '\0';
                changed = true;
            }
            if (changed) ctx->presetScrollY = 0.0f;
        }
    }

    // 鼠标滚轮滚动音色列表
    if (CheckCollisionPointRec(mouse, presetListRect)) {
        float wheel = GetMouseWheelMove();
        if (wheel != 0.0f) {
            ctx->presetScrollY -= wheel * 72.0f;
        }
    }

    // 统计过滤后预设数量以钳制滚动偏移
    const float rowH = 24.0f;
    int matchCount = 0;
    for (int i = 0; i < ctx->presetCount; i++) {
        const char* pname = GetPresetNameSafe(ctx, i);
        const char* idxLabel = TextFormat("%03d %s", i, pname);
        if (ContainsCaseInsensitive(idxLabel, ctx->searchQuery)) {
            matchCount++;
        }
    }
    float maxScroll = fmaxf(0.0f, matchCount * rowH - presetListRect.height);
    if (ctx->presetScrollY < 0.0f) ctx->presetScrollY = 0.0f;
    if (ctx->presetScrollY > maxScroll) ctx->presetScrollY = maxScroll;

    if (!IsMouseButtonPressed(MOUSE_LEFT_BUTTON)) return;

    if (!inPanel) {
        ctx->searchFocused = false;
        return;
    }

    // 处理搜索框聚焦状态
    if (ctx->searchLen > 0 && CheckCollisionPointRec(mouse, searchClearBtn)) {
        ctx->searchQuery[0] = '\0';
        ctx->searchLen = 0;
        ctx->presetScrollY = 0.0f;
        ctx->searchFocused = true;
        return;
    }
    ctx->searchFocused = CheckCollisionPointRec(mouse, searchBox);
    if (ctx->searchFocused) return;

    // 头部按钮
    if (CheckCollisionPointRec(mouse, btnClose)) {
        ctx->showTimbrePanel = false;
        ctx->searchFocused = false;
        return;
    }
    if (CheckCollisionPointRec(mouse, btnResetAll)) {
        ResetAllTimbreControls(ctx);
        return;
    }

    // 全局旋律通道行
    if (CheckCollisionPointRec(mouse, globalToggleBtn)) {
        if (ctx->globalLockEnabled) {
            ctx->globalLockEnabled = false;
            ApplyAllChannelPresets(ctx);
        } else {
            ctx->selectedChannel = -1;
        }
        return;
    }
    if (CheckCollisionPointRec(mouse, globalRow)) {
        ctx->selectedChannel = -1;
        return;
    }

    // 左栏：16 通道行
    for (int ch = 0; ch < MAX_CHANNELS; ch++) {
        Rectangle row = { leftX, listTop + 32.0f + ch * 25.0f, leftW, 23.0f };
        if (!CheckCollisionPointRec(mouse, row)) continue;

        Rectangle btnLock = { row.x + row.width - 78.0f, row.y + 2.0f, 24.0f, 19.0f };
        Rectangle btnMute = { row.x + row.width - 52.0f, row.y + 2.0f, 24.0f, 19.0f };
        Rectangle btnSolo = { row.x + row.width - 26.0f, row.y + 2.0f, 24.0f, 19.0f };

        if (CheckCollisionPointRec(mouse, btnLock)) {
            if (ctx->channels[ch].locked) {
                ctx->channels[ch].locked = false;
                ApplyChannelEffectivePreset(ctx, ch);
            } else {
                ctx->channels[ch].locked = true;
                ctx->channels[ch].lockedPresetIdx = GetChannelDisplayPresetIdx(ctx, ch);
                ApplyChannelEffectivePreset(ctx, ch);
            }
        } else if (CheckCollisionPointRec(mouse, btnMute)) {
            ctx->channels[ch].muted = !ctx->channels[ch].muted;
            SilenceMutedChannels(ctx);
        } else if (CheckCollisionPointRec(mouse, btnSolo)) {
            ctx->channels[ch].solo = !ctx->channels[ch].solo;
            SilenceMutedChannels(ctx);
        } else {
            ctx->selectedChannel = ch;
        }
        return;
    }

    // 右栏：快速解锁按钮
    if (CheckCollisionPointRec(mouse, targetUnlockBtn)) {
        if (ctx->selectedChannel < 0) {
            if (ctx->globalLockEnabled) {
                ctx->globalLockEnabled = false;
                ApplyAllChannelPresets(ctx);
            }
        } else {
            int ch = ctx->selectedChannel;
            if (ctx->channels[ch].locked) {
                ctx->channels[ch].locked = false;
                ApplyChannelEffectivePreset(ctx, ch);
            }
        }
        return;
    }

    // 右栏：点击 SF2 音色列表行（点击即生效并锁定）
    if (CheckCollisionPointRec(mouse, presetListRect)) {
        float relY = mouse.y - presetListRect.y + ctx->presetScrollY;
        int targetMatchIdx = (int)(relY / rowH);
        int curMatch = 0;
        for (int i = 0; i < ctx->presetCount; i++) {
            const char* pname = GetPresetNameSafe(ctx, i);
            const char* idxLabel = TextFormat("%03d %s", i, pname);
            if (!ContainsCaseInsensitive(idxLabel, ctx->searchQuery)) continue;

            if (curMatch == targetMatchIdx) {
                if (ctx->selectedChannel < 0) {
                    ctx->globalLockEnabled = true;
                    ctx->globalLockedPresetIdx = i;
                    for (int ch = 0; ch < MAX_CHANNELS; ch++) {
                        if (ch != 9) ctx->channels[ch].locked = false;
                    }
                    ApplyAllChannelPresets(ctx);
                } else {
                    int ch = ctx->selectedChannel;
                    ctx->channels[ch].locked = true;
                    ctx->channels[ch].lockedPresetIdx = i;
                    ApplyChannelEffectivePreset(ctx, ch);
                }
                return;
            }
            curMatch++;
        }
    }
}

static void UpdateInputAndControls(AppContext* ctx, Rectangle seekBarRect, Rectangle seekHitBox, bool* outIsHoverSeek) {
    if (!ctx->isPaused && ctx->currentMsec >= ctx->totalMsec) {
        PlaylistStepTrack(ctx, 1, true);
    }

    bool browserConsumed = false;
    UpdateFileBrowser(ctx, &browserConsumed);
    if (browserConsumed) {
        ctx->hoveredHudChannel = -1;
        *outIsHoverSeek = false;
        return;
    }

    bool mouseInPlaylist = false;
    bool mouseInTimbre = false;
    bool escConsumed = false;
    UpdatePlaylistPanel(ctx, &mouseInPlaylist);
    UpdateTimbrePanel(ctx, &mouseInTimbre, &escConsumed);
    bool mouseInOverlay = mouseInPlaylist || mouseInTimbre;

    if (!ctx->searchFocused) {
        if (IsKeyPressed(KEY_TAB) || IsKeyPressed(KEY_I)) {
            ctx->showTimbrePanel = !ctx->showTimbrePanel;
            if (!ctx->showTimbrePanel) ctx->searchFocused = false;
        }
        if (IsKeyPressed(KEY_P)) {
            ctx->showPlaylistPanel = !ctx->showPlaylistPanel;
        }
        if (IsKeyPressed(KEY_O)) {
            OpenFileBrowser(ctx);
            *outIsHoverSeek = false;
            return;
        }
        if (!escConsumed && IsKeyPressed(KEY_ESCAPE)) {
            if (ctx->showTimbrePanel) {
                ctx->showTimbrePanel = false;
                ctx->searchFocused = false;
            } else if (ctx->showPlaylistPanel) {
                ctx->showPlaylistPanel = false;
            }
        }
        if (IsKeyPressed(KEY_M)) ToggleViewMode(ctx);
        if (IsKeyPressed(KEY_MINUS) || IsKeyPressed(KEY_KP_SUBTRACT)) {
            ctx->lookaheadMsec = fmin(MAX_LOOKAHEAD_MSEC, ctx->lookaheadMsec + 250.0);
        }
        if (IsKeyPressed(KEY_EQUAL) || IsKeyPressed(KEY_KP_ADD)) {
            ctx->lookaheadMsec = fmax(MIN_LOOKAHEAD_MSEC, ctx->lookaheadMsec - 250.0);
        }

        if (IsKeyPressed(KEY_SPACE)) ctx->isPaused = !ctx->isPaused;
        if (IsKeyPressed(KEY_LEFT))  SeekMidiTo(ctx, ctx->currentMsec - 5000.0);
        if (IsKeyPressed(KEY_RIGHT)) SeekMidiTo(ctx, ctx->currentMsec + 5000.0);
        if (IsKeyPressed(KEY_L))     CyclePlayMode(ctx);
        if (IsKeyPressed(KEY_LEFT_BRACKET))  PlaylistStepTrack(ctx, -1, false);
        if (IsKeyPressed(KEY_RIGHT_BRACKET)) PlaylistStepTrack(ctx, 1, false);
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
    }

    Vector2 mousePos = GetMousePosition();
    ctx->hoveredHudChannel = -1;
    if (!mouseInOverlay) {
        for (int ch = 0; ch < MAX_CHANNELS; ch++) {
            if (CheckCollisionPointRec(mousePos, GetHudChannelSwatchRect(ch))) {
                ctx->hoveredHudChannel = ch;
                break;
            }
        }
    }

    if (!mouseInOverlay && IsMouseButtonPressed(MOUSE_LEFT_BUTTON)) {
        if (CheckCollisionPointRec(mousePos, GetHudModeButtonRect())) {
            ToggleViewMode(ctx);
            *outIsHoverSeek = false;
            return;
        }
        if (CheckCollisionPointRec(mousePos, GetHudTimbreButtonRect())) {
            ctx->showTimbrePanel = !ctx->showTimbrePanel;
            if (!ctx->showTimbrePanel) ctx->searchFocused = false;
            *outIsHoverSeek = false;
            return;
        }
        if (CheckCollisionPointRec(mousePos, GetHudPlaylistButtonRect())) {
            ctx->showPlaylistPanel = !ctx->showPlaylistPanel;
            *outIsHoverSeek = false;
            return;
        }
        if (CheckCollisionPointRec(mousePos, GetHudOpenButtonRect())) {
            OpenFileBrowser(ctx);
            *outIsHoverSeek = false;
            return;
        }
        if (CheckCollisionPointRec(mousePos, GetHudPlayModeButtonRect())) {
            CyclePlayMode(ctx);
            *outIsHoverSeek = false;
            return;
        }
        if (ctx->hoveredHudChannel != -1) {
            ctx->showTimbrePanel = true;
            ctx->selectedChannel = ctx->hoveredHudChannel;
            ctx->searchFocused = false;
            *outIsHoverSeek = false;
            return;
        }
    }

    bool isHoverSeek = !mouseInOverlay && CheckCollisionPointRec(mousePos, seekHitBox);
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
    if (!mouseInOverlay && mousePos.y >= kbY && mousePos.y <= SCREEN_HEIGHT) {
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
                int relPreset = (ctx->mousePlayPresetIdx >= 0) ? ctx->mousePlayPresetIdx : 0;
                tsf_note_off(ctx->soundFont, relPreset, ctx->mouseLastKey);
                ctx->keyPressed[ctx->mouseLastKey] = false;
            }
            int playPreset = GetMousePreviewPresetIndex(ctx);
            int previewCh = (ctx->selectedChannel >= 0) ? ctx->selectedChannel : 0;
            tsf_note_on(ctx->soundFont, playPreset, hoveredKey, 0.9f);
            ctx->mousePlayPresetIdx = playPreset;
            ctx->keyPressed[hoveredKey] = true;
            ctx->keyChannel[hoveredKey] = previewCh;
            ctx->keyGlow[hoveredKey] = 0.9f;
            ctx->channelActivity[previewCh] = 1.0f;
            if (ctx->viewMode == VIEW_FALLING) {
                Color sparkColor = GetNoteColor(previewCh, IsBlackKey(hoveredKey));
                float centerX = ctx->layout.keyX[hoveredKey] + ctx->layout.keyW[hoveredKey] * 0.5f;
                SpawnSpark(ctx, centerX, kbY, sparkColor, 8);
                SpawnRipple(ctx, centerX, kbY, sparkColor);
            }
            ctx->mouseLastKey = hoveredKey;
        }
    } else if (ctx->mouseLastKey != -1) {
        int relPreset = (ctx->mousePlayPresetIdx >= 0) ? ctx->mousePlayPresetIdx : 0;
        tsf_note_off(ctx->soundFont, relPreset, ctx->mouseLastKey);
        ctx->keyPressed[ctx->mouseLastKey] = false;
        ctx->mouseLastKey = -1;
        ctx->mousePlayPresetIdx = -1;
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

    if (ctx->viewMode == VIEW_FALLING) {
        double now = ctx->currentMsec;
        if (!ctx->isPaused) {
            for (int i = 0; i < ctx->songNoteCount; i++) {
                SongNote* n = &ctx->songNotes[i];
                if (n->startMsec > now) break;
                if (!n->triggered) {
                    n->triggered = true;
                    if ((now - n->startMsec) < 150.0 && IsChannelAudible(ctx, n->channel) &&
                        n->key >= 21 && n->key <= 108) {
                        Color sparkColor = GetNoteColor(n->channel, IsBlackKey(n->key));
                        float centerX = ctx->layout.keyX[n->key] + ctx->layout.keyW[n->key] * 0.5f;
                        SpawnSpark(ctx, centerX, kbY, sparkColor, 8);
                        SpawnRipple(ctx, centerX, kbY, sparkColor);
                    }
                }
            }
        }

        for (int k = 21; k <= 108; k++) {
            if (ctx->keyPressed[k]) {
                if (!ctx->isPaused && GetRandomValue(0, 100) < 35) {
                    Color sparkColor = GetNoteColor(ctx->keyChannel[k], IsBlackKey(k));
                    float centerX = ctx->layout.keyX[k] + ctx->layout.keyW[k] * 0.5f;
                    SpawnSpark(ctx, centerX, kbY, sparkColor, 1);
                }
            } else if (ctx->keyGlow[k] > 0.0f) {
                ctx->keyGlow[k] = fmaxf(0.0f, ctx->keyGlow[k] - 4.5f * dt);
            }
        }
    } else if (!ctx->isPaused) {
        for (int k = 21; k <= 108; k++) {
            bool pressed = ctx->keyPressed[k];
            int ch = ctx->keyChannel[k];
            Color sparkColor = GetNoteColor(ch, IsBlackKey(k));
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

static void DrawBackgroundGrid(const AppContext* ctx) {
    const KeyboardLayout* layout = &ctx->layout;
    float kbY = layout->keyboardY;

    if (ctx->viewMode == VIEW_FALLING && ctx->beatLineCount > 0) {
        double now = ctx->currentMsec;
        double winEnd = now + ctx->lookaheadMsec;
        float fallH = kbY - HUD_HEIGHT;
        for (int i = 0; i < ctx->beatLineCount; i++) {
            double t = ctx->beatLines[i].timeMsec;
            if (t < now) continue;
            if (t > winEnd) break;
            float y = kbY - (float)((t - now) * fallH / ctx->lookaheadMsec);
            if (y >= HUD_HEIGHT && y <= kbY) {
                Color lineCol = ctx->beatLines[i].isMeasure ? Fade(WHITE, 0.13f) : Fade(WHITE, 0.045f);
                DrawLine(0, (int)y, SCREEN_WIDTH, (int)y, lineCol);
            }
        }
    }

    for (int k = 24; k <= 108; k += 12) {
        DrawLine((int)layout->keyX[k], (int)HUD_HEIGHT, (int)layout->keyX[k], (int)kbY, Fade(WHITE, 0.06f));
        DrawText(TextFormat("C%d", (k / 12) - 1), (int)layout->keyX[k] + 4, (int)kbY - 20, 12, Fade(WHITE, 0.22f));
    }
}

static bool CalcFallingNoteRect(const AppContext* ctx, const SongNote* n, float kbY, float fallH,
                                double now, Rectangle* outRect, bool* outHitting) {
    float yTop = kbY - (float)((n->endMsec - now) * fallH / ctx->lookaheadMsec);
    float yBottom = kbY - (float)((n->startMsec - now) * fallH / ctx->lookaheadMsec);

    float drawTop = fmaxf(HUD_HEIGHT, yTop);
    float drawBottom = fminf(kbY, yBottom);
    float drawH = drawBottom - drawTop;
    if (drawH <= 1.5f) return false;

    // 在同键连奏音符间保留 2px 微间隙，保证端盖与玻璃描边清晰独立
    if (yTop >= HUD_HEIGHT && drawH > 5.0f) {
        drawTop += 2.0f;
        drawH -= 2.0f;
    }

    *outRect = (Rectangle){
        ctx->layout.keyX[n->key] + 1.2f,
        drawTop,
        ctx->layout.keyW[n->key] - 2.4f,
        drawH
    };
    *outHitting = (n->startMsec <= now && n->endMsec >= now);
    return true;
}

static void DrawFallingSynthesia(const AppContext* ctx) {
    float kbY = ctx->layout.keyboardY;
    float fallH = kbY - HUD_HEIGHT;
    double now = ctx->currentMsec;
    double winEnd = now + ctx->lookaheadMsec;

    // 分白键、黑键两遍绘制；每遍按「外发光晕合批 -> 主体玻璃与顶层高光」绘制
    for (int pass = 0; pass < 2; pass++) {
        bool drawBlack = (pass == 1);

        // Sub-pass A: 底层外发光晕（BLEND_ADDITIVE 合批）
        BeginBlendMode(BLEND_ADDITIVE);
        for (int i = 0; i < ctx->songNoteCount; i++) {
            const SongNote* n = &ctx->songNotes[i];
            if (n->startMsec > winEnd) break;
            if (n->endMsec < now || n->key < 21 || n->key > 108) continue;
            if (IsBlackKey(n->key) != drawBlack) continue;
            if (!IsChannelAudible(ctx, n->channel)) continue;

            Rectangle rect;
            bool hitting = false;
            if (!CalcFallingNoteRect(ctx, n, kbY, fallH, now, &rect, &hitting)) continue;
            CrystalBarColors cc = ComputeCrystalColors(n->channel, drawBlack, n->velocity, hitting);
            DrawCrystalBarGlow(rect, drawBlack, &cc, hitting);
        }
        EndBlendMode();

        // Sub-pass B: 中层玻璃主体+描边 & 顶层中央灯芯+起音白端盖（或静音虚影）
        for (int i = 0; i < ctx->songNoteCount; i++) {
            const SongNote* n = &ctx->songNotes[i];
            if (n->startMsec > winEnd) break;
            if (n->endMsec < now || n->key < 21 || n->key > 108) continue;
            if (IsBlackKey(n->key) != drawBlack) continue;

            Rectangle rect;
            bool hitting = false;
            if (!CalcFallingNoteRect(ctx, n, kbY, fallH, now, &rect, &hitting)) continue;

            if (!IsChannelAudible(ctx, n->channel)) {
                DrawMutedCrystalGhost(rect, n->channel, drawBlack);
            } else {
                CrystalBarColors cc = ComputeCrystalColors(n->channel, drawBlack, n->velocity, hitting);
                DrawCrystalBarBodyAndTop(rect, drawBlack, &cc, hitting);
            }
        }
    }
}

static bool CalcRisingBarRect(const AppContext* ctx, const NoteBar* bar, float kbY, Rectangle* outRect) {
    if (!bar->active || bar->height < 2.0f) return false;
    if (bar->key < 21 || bar->key > 108) return false;

    float drawTop = fmaxf(HUD_HEIGHT, bar->y);
    float drawBottom = fminf(kbY, bar->y + bar->height);
    float drawH = drawBottom - drawTop;
    if (drawH <= 1.5f) return false;

    if (!bar->growing && bar->y >= HUD_HEIGHT && drawH > 5.0f) {
        drawTop += 2.0f;
        drawH -= 2.0f;
    }

    *outRect = (Rectangle){
        ctx->layout.keyX[bar->key] + 1.2f,
        drawTop,
        ctx->layout.keyW[bar->key] - 2.4f,
        drawH
    };
    return true;
}

static void DrawRisingWaterfall(const AppContext* ctx) {
    float kbY = ctx->layout.keyboardY;

    for (int pass = 0; pass < 2; pass++) {
        bool drawBlack = (pass == 1);

        // Sub-pass A: 底层外发光晕（BLEND_ADDITIVE 合批）
        BeginBlendMode(BLEND_ADDITIVE);
        for (int i = 0; i < MAX_BARS; i++) {
            const NoteBar* bar = &ctx->bars[i];
            Rectangle rect;
            if (!CalcRisingBarRect(ctx, bar, kbY, &rect)) continue;
            if (IsBlackKey(bar->key) != drawBlack) continue;
            if (!IsChannelAudible(ctx, bar->channel)) continue;

            float vel = fmaxf(0.35f, bar->velocity);
            CrystalBarColors cc = ComputeCrystalColors(bar->channel, drawBlack, vel, bar->growing);
            DrawCrystalBarGlow(rect, drawBlack, &cc, bar->growing);
        }
        EndBlendMode();

        // Sub-pass B: 中层玻璃主体+描边 & 顶层灯芯+起音端盖
        for (int i = 0; i < MAX_BARS; i++) {
            const NoteBar* bar = &ctx->bars[i];
            Rectangle rect;
            if (!CalcRisingBarRect(ctx, bar, kbY, &rect)) continue;
            if (IsBlackKey(bar->key) != drawBlack) continue;

            if (!IsChannelAudible(ctx, bar->channel)) {
                DrawMutedCrystalGhost(rect, bar->channel, drawBlack);
            } else {
                float vel = fmaxf(0.35f, bar->velocity);
                CrystalBarColors cc = ComputeCrystalColors(bar->channel, drawBlack, vel, bar->growing);
                DrawCrystalBarBodyAndTop(rect, drawBlack, &cc, bar->growing);
            }
        }
    }
}

static void DrawWaterfallAndParticles(const AppContext* ctx) {
    float kbY = ctx->layout.keyboardY;

    if (ctx->viewMode == VIEW_FALLING) {
        DrawFallingSynthesia(ctx);
    } else {
        DrawRisingWaterfall(ctx);
    }

    // 叠加混合特效层（按对应通道颜色发光）
    BeginBlendMode(BLEND_ADDITIVE);
    DrawLineEx((Vector2){ 0, kbY }, (Vector2){ (float)SCREEN_WIDTH, kbY }, 2.0f, (Color){ 0, 200, 255, 130 });

    for (int k = 21; k <= 108; k++) {
        if (ctx->keyGlow[k] > 0.01f) {
            Color glow = GetNoteColor(ctx->keyChannel[k], IsBlackKey(k));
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

    // 立体黑键（按下时使用对应通道高饱和高亮）
    for (int k = 21; k <= 108; k++) {
        if (!IsBlackKey(k)) continue;
        float glow = ctx->keyGlow[k];
        float h = KEYBOARD_HEIGHT * 0.62f;
        float pressOffset = ctx->keyPressed[k] ? 2.5f : (glow * 1.5f);

        DrawRectangleRounded((Rectangle){ ctx->layout.keyX[k] + 2, kbY + 2, ctx->layout.keyW[k], h }, 0.15f, 4, Fade(BLACK, 0.5f));
        Color targetCol = GetChannelColor(ctx->keyChannel[k]);
        Color keyColor = {
            (unsigned char)(26 + (targetCol.r * 0.85f - 26.0f) * glow),
            (unsigned char)(28 + (targetCol.g * 0.85f - 28.0f) * glow),
            (unsigned char)(34 + (targetCol.b * 0.85f - 34.0f) * glow),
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

static void DrawHudButton(Rectangle rect, const char* text, bool active, Color accent, Vector2 mouse) {
    bool hover = CheckCollisionPointRec(mouse, rect);
    Color bg = active ? Fade(accent, 0.28f) : (hover ? (Color){ 42, 48, 66, 255 } : (Color){ 26, 30, 42, 255 });
    Color border = active ? accent : (hover ? Fade(WHITE, 0.6f) : Fade(WHITE, 0.22f));
    DrawRectangleRounded(rect, 0.35f, 4, bg);
    DrawRectangleRoundedLinesEx(rect, 0.35f, 4, 1.0f, border);
    int tw = MeasureText(text, 12);
    DrawText(text, (int)(rect.x + (rect.width - tw) * 0.5f), (int)(rect.y + 5.0f), 12, active ? RAYWHITE : (Color){ 210, 222, 240, 255 });
}

static void DrawHudAndSeekBar(AppContext* ctx, Rectangle seekBarRect, bool isHoverSeek, float dt) {
    DrawRectangle(0, 0, SCREEN_WIDTH, (int)HUD_HEIGHT, (Color){ 10, 12, 18, 242 });
    Vector2 mouse = GetMousePosition();

    // 1. 左侧文件信息 + 16 通道实时指示灯（可点击打开音色面板）
    BeginScissorMode(16, 0, 326, 46);
    DrawText(TextFormat("SF2 : %s", ctx->currentSf2Name), 18, 7, 17, (Color){ 140, 220, 255, 255 });
    DrawText(TextFormat("MID : %s", ctx->currentMidName), 18, 26, 17, (Color){ 255, 200, 140, 255 });
    EndScissorMode();

    // 16 通道微型色块指示器（CH 1 ~ 16）
    for (int ch = 0; ch < MAX_CHANNELS; ch++) {
        Rectangle r = GetHudChannelSwatchRect(ch);
        float act = ctx->channelActivity[ch];
        Color c = GetChannelColor(ch);
        bool audible = IsChannelAudible(ctx, ch);
        bool effLocked = ctx->channels[ch].locked || (ctx->globalLockEnabled && ch != 9);
        bool selected = (ctx->showTimbrePanel && ctx->selectedChannel == ch);
        bool hovered = (ctx->hoveredHudChannel == ch);

        float alpha = audible ? (0.24f + act * 0.76f) : 0.12f;
        DrawRectangleRounded(r, 0.3f, 2, Fade(c, alpha));
        if (!audible) {
            DrawLine((int)r.x + 2, (int)(r.y + r.height - 2), (int)(r.x + r.width - 2), (int)r.y + 2, Fade(RED, 0.85f));
        }
        if (ctx->channels[ch].solo) {
            DrawRectangleRoundedLinesEx((Rectangle){ r.x - 1, r.y - 1, r.width + 2, r.height + 2 }, 0.3f, 2, 1.2f, YELLOW);
        } else if (selected || hovered || act > 0.25f) {
            DrawRectangleRoundedLinesEx((Rectangle){ r.x - 1, r.y - 1, r.width + 2, r.height + 2 }, 0.3f, 2, 1.0f, WHITE);
        }
        if (effLocked) {
            DrawRectangle((int)(r.x + r.width - 4), (int)(r.y + 1), 3, 3, (Color){ 255, 220, 80, 255 });
        }
    }

    // 2. 中间控制按钮、状态与时间
    const char* modeLabel = (ctx->viewMode == VIEW_FALLING) ? "FALL [M]" : "RISE [M]";
    DrawHudButton(GetHudModeButtonRect(), modeLabel, ctx->viewMode == VIEW_FALLING, (Color){ 0, 210, 255, 255 }, mouse);

    int lockedCount = 0;
    for (int ch = 0; ch < MAX_CHANNELS; ch++) {
        if (ctx->channels[ch].locked) lockedCount++;
    }
    const char* timbreLabel = ctx->globalLockEnabled
                                  ? "TIMBRE:ALL"
                                  : (lockedCount > 0 ? TextFormat("TIMBRE:%d", lockedCount) : "TIMBRE [I]");
    DrawHudButton(GetHudTimbreButtonRect(), timbreLabel, ctx->showTimbrePanel || ctx->globalLockEnabled || lockedCount > 0,
                  (Color){ 255, 195, 65, 255 }, mouse);

    const char* listLabel = (ctx->playlistCount > 0) ? TextFormat("LIST (%d) [P]", ctx->playlistCount) : "LIST [P]";
    DrawHudButton(GetHudPlaylistButtonRect(), listLabel, ctx->showPlaylistPanel, (Color){ 120, 235, 175, 255 }, mouse);
    DrawHudButton(GetHudOpenButtonRect(), "OPEN [O]", ctx->showFileBrowser, (Color){ 165, 185, 255, 255 }, mouse);

    const char* playModeHudText = "LIST [L]";
    Color playModeAccent = (Color){ 110, 225, 255, 255 };
    if (ctx->playMode == PLAY_SINGLE_LOOP) {
        playModeHudText = "1-LOOP [L]";
        playModeAccent = (Color){ 255, 195, 75, 255 };
    } else if (ctx->playMode == PLAY_SHUFFLE) {
        playModeHudText = "SHUF [L]";
        playModeAccent = (Color){ 235, 130, 255, 255 };
    }
    DrawHudButton(GetHudPlayModeButtonRect(), playModeHudText, true, playModeAccent, mouse);

    const char* timeStatusText = TextFormat("%s  %s / %s",
                                            ctx->isPaused ? "[PAUSED]" : "[PLAYING]",
                                            FormatTime(ctx->currentMsec), FormatTime(ctx->totalMsec));
    DrawText(timeStatusText, 346, 38, 17, ctx->isPaused ? YELLOW : RAYWHITE);

    if (ctx->hoveredHudChannel != -1) {
        int hch = ctx->hoveredHudChannel;
        const char* hname = GetPresetNameSafe(ctx, GetChannelDisplayPresetIdx(ctx, hch));
        BeginScissorMode(562, 35, 280, 24);
        DrawText(TextFormat("CH%02d: %s", hch + 1, hname), 564, 39, 13, GetChannelColor(hch));
        EndScissorMode();
    } else {
        const char* infoLine = (ctx->viewMode == VIEW_FALLING)
                                   ? TextFormat("SPD:%.1fx | VOL:%d%% | WIN:%.1fs [-/=] | [/]",
                                                ctx->playbackSpeed, (int)(ctx->masterVolume * 100), (float)(ctx->lookaheadMsec / 1000.0))
                                   : TextFormat("SPD:%.1fx [1/2/3] | VOL:%d%% | [/] Track",
                                                ctx->playbackSpeed, (int)(ctx->masterVolume * 100));
        DrawText(infoLine, 564, 40, 12, (Color){ 145, 165, 190, 255 });
    }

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

static void DrawTimbrePanel(const AppContext* ctx) {
    if (!ctx->showTimbrePanel) return;

    Rectangle panel = GetTimbrePanelRect();
    Vector2 mouse = GetMousePosition();

    // 阴影与半透明底板
    DrawRectangleRounded((Rectangle){ panel.x + 4, panel.y + 4, panel.width, panel.height }, 0.03f, 8, Fade(BLACK, 0.55f));
    DrawRectangleRounded(panel, 0.03f, 8, (Color){ 13, 17, 27, 236 });
    DrawRectangleRoundedLinesEx(panel, 0.03f, 8, 1.5f, (Color){ 55, 175, 235, 180 });

    // 头部标题栏
    DrawText("TIMBRE LOCKER & CHANNEL MIXER", (int)panel.x + 14, (int)panel.y + 13, 15, (Color){ 140, 225, 255, 255 });
    Rectangle btnResetAll = { panel.x + panel.width - 134.0f, panel.y + 9.0f, 88.0f, 24.0f };
    Rectangle btnClose    = { panel.x + panel.width - 38.0f,  panel.y + 9.0f, 26.0f, 24.0f };
    DrawHudButton(btnResetAll, "RESET ALL", false, (Color){ 255, 120, 90, 255 }, mouse);
    DrawHudButton(btnClose, "X", false, (Color){ 255, 90, 90, 255 }, mouse);
    DrawLine((int)panel.x + 10, (int)panel.y + 37, (int)(panel.x + panel.width - 10), (int)panel.y + 37, Fade(WHITE, 0.12f));

    // 左栏：全局旋律替换 + 16 通道混音器
    float leftX = panel.x + 12.0f;
    float leftW = 336.0f;
    float listTop = panel.y + 42.0f;

    Rectangle globalRow = { leftX, listTop, leftW, 26.0f };
    bool globalSelected = (ctx->selectedChannel == -1);
    DrawRectangleRounded(globalRow, 0.25f, 4,
                         globalSelected ? (Color){ 36, 56, 84, 255 } : (Color){ 22, 27, 40, 255 });
    if (globalSelected || ctx->globalLockEnabled) {
        DrawRectangleRoundedLinesEx(globalRow, 0.25f, 4, 1.0f,
                                    ctx->globalLockEnabled ? (Color){ 255, 200, 65, 255 } : (Color){ 90, 205, 255, 255 });
    }
    DrawText("GLOBAL (Melodic)", (int)globalRow.x + 8, (int)globalRow.y + 6, 13, (Color){ 255, 215, 120, 255 });

    BeginScissorMode((int)globalRow.x + 132, (int)globalRow.y, 146, (int)globalRow.height);
    const char* gName = ctx->globalLockEnabled ? GetPresetNameSafe(ctx, ctx->globalLockedPresetIdx) : "Per-Channel";
    DrawText(gName, (int)globalRow.x + 134, (int)globalRow.y + 7, 12,
             ctx->globalLockEnabled ? WHITE : (Color){ 140, 152, 175, 255 });
    EndScissorMode();

    Rectangle globalToggleBtn = { globalRow.x + globalRow.width - 54.0f, globalRow.y + 3.0f, 48.0f, 20.0f };
    DrawHudButton(globalToggleBtn, ctx->globalLockEnabled ? "UNLOCK" : "PICK",
                  ctx->globalLockEnabled, (Color){ 255, 195, 65, 255 }, mouse);

    for (int ch = 0; ch < MAX_CHANNELS; ch++) {
        Rectangle row = { leftX, listTop + 32.0f + ch * 25.0f, leftW, 23.0f };
        bool selected = (ctx->selectedChannel == ch);
        bool hoverRow = CheckCollisionPointRec(mouse, row);
        bool audible = IsChannelAudible(ctx, ch);
        Color chCol = GetChannelColor(ch);

        Color rowBg = selected ? (Color){ 34, 48, 72, 255 }
                               : (hoverRow ? (Color){ 26, 32, 48, 255 } : (Color){ 19, 23, 34, 240 });
        DrawRectangleRounded(row, 0.22f, 4, rowBg);
        if (selected) {
            DrawRectangleRoundedLinesEx(row, 0.22f, 4, 1.0f, Fade(chCol, 0.9f));
        }

        // 通道颜色块 + 活跃发光
        float act = ctx->channelActivity[ch];
        DrawRectangleRounded((Rectangle){ row.x + 5, row.y + 5, 10, 13 }, 0.3f, 2, Fade(chCol, audible ? (0.45f + 0.55f * act) : 0.2f));
        const char* chLabel = (ch == 9) ? "10D" : TextFormat("%02d", ch + 1);
        Color labelCol = ctx->channels[ch].usedInMidi ? RAYWHITE : (Color){ 115, 125, 145, 255 };
        DrawText(chLabel, (int)row.x + 20, (int)row.y + 5, 12, labelCol);

        int dispIdx = GetChannelDisplayPresetIdx(ctx, ch);
        const char* pName = GetPresetNameSafe(ctx, dispIdx);
        bool effLocked = ctx->channels[ch].locked || (ctx->globalLockEnabled && ch != 9);
        Color nameCol = !audible ? (Color){ 95, 102, 118, 255 }
                                 : (effLocked ? (Color){ 255, 225, 130, 255 } : (Color){ 185, 200, 225, 255 });

        BeginScissorMode((int)row.x + 48, (int)row.y, (int)row.width - 130, (int)row.height);
        DrawText(pName, (int)row.x + 50, (int)row.y + 5, 12, nameCol);
        EndScissorMode();

        Rectangle btnLock = { row.x + row.width - 78.0f, row.y + 2.0f, 24.0f, 19.0f };
        Rectangle btnMute = { row.x + row.width - 52.0f, row.y + 2.0f, 24.0f, 19.0f };
        Rectangle btnSolo = { row.x + row.width - 26.0f, row.y + 2.0f, 24.0f, 19.0f };

        DrawHudButton(btnLock, "L", ctx->channels[ch].locked, (Color){ 255, 200, 65, 255 }, mouse);
        DrawHudButton(btnMute, "M", ctx->channels[ch].muted,  (Color){ 255, 85, 95, 255 }, mouse);
        DrawHudButton(btnSolo, "S", ctx->channels[ch].solo,   (Color){ 95, 235, 140, 255 }, mouse);
    }

    // 右栏：当前目标详情、搜索框与可滚动 SF2 音色列表
    float rightX = leftX + leftW + 10.0f;
    float rightW = panel.x + panel.width - rightX - 12.0f;

    Rectangle targetBox = { rightX, listTop, rightW, 34.0f };
    DrawRectangleRounded(targetBox, 0.2f, 4, (Color){ 20, 26, 38, 255 });
    DrawRectangleRoundedLinesEx(targetBox, 0.2f, 4, 1.0f, Fade(WHITE, 0.1f));

    bool targetLocked = (ctx->selectedChannel < 0) ? ctx->globalLockEnabled : ctx->channels[ctx->selectedChannel].locked;
    int targetPresetIdx = GetMousePreviewPresetIndex(ctx);
    const char* targetTitle = (ctx->selectedChannel < 0)
                                  ? "TARGET: GLOBAL (Melodic CH)"
                                  : TextFormat(ctx->selectedChannel == 9 ? "TARGET: CH 10 (DRUMS)" : "TARGET: CH %02d", ctx->selectedChannel + 1);

    BeginScissorMode((int)targetBox.x + 6, (int)targetBox.y, (int)targetBox.width - 80, (int)targetBox.height);
    DrawText(targetTitle, (int)targetBox.x + 8, (int)targetBox.y + 4, 12,
             (ctx->selectedChannel < 0) ? (Color){ 255, 215, 120, 255 } : GetChannelColor(ctx->selectedChannel));
    DrawText(TextFormat("[%03d] %s", targetPresetIdx, GetPresetNameSafe(ctx, targetPresetIdx)),
             (int)targetBox.x + 8, (int)targetBox.y + 18, 12, RAYWHITE);
    EndScissorMode();

    if (targetLocked) {
        Rectangle targetUnlockBtn = { rightX + rightW - 70.0f, listTop + 6.0f, 64.0f, 22.0f };
        DrawHudButton(targetUnlockBtn, "UNLOCK", true, (Color){ 255, 195, 65, 255 }, mouse);
    }

    Rectangle searchBox = { rightX, listTop + 40.0f, rightW, 30.0f };
    DrawRectangleRounded(searchBox, 0.22f, 4, (Color){ 16, 20, 30, 255 });
    DrawRectangleRoundedLinesEx(searchBox, 0.22f, 4, 1.2f,
                                ctx->searchFocused ? (Color){ 0, 215, 255, 255 } : Fade(WHITE, 0.18f));
    if (ctx->searchLen > 0) {
        BeginScissorMode((int)searchBox.x + 8, (int)searchBox.y, (int)searchBox.width - 46, (int)searchBox.height);
        DrawText(ctx->searchFocused ? TextFormat("%s_", ctx->searchQuery) : ctx->searchQuery,
                 (int)searchBox.x + 10, (int)searchBox.y + 8, 14, RAYWHITE);
        EndScissorMode();
        Rectangle searchClearBtn = { searchBox.x + searchBox.width - 36.0f, searchBox.y + 4.0f, 30.0f, 22.0f };
        DrawHudButton(searchClearBtn, "CLR", false, (Color){ 255, 120, 90, 255 }, mouse);
    } else {
        DrawText(ctx->searchFocused ? "Type instrument name or #..._" : "Search SF2 presets (e.g. Piano, Strings)...",
                 (int)searchBox.x + 10, (int)searchBox.y + 8, 13,
                 ctx->searchFocused ? (Color){ 140, 220, 255, 255 } : (Color){ 115, 128, 150, 255 });
    }

    Rectangle presetListRect = { rightX, searchBox.y + 36.0f, rightW, panel.y + panel.height - (searchBox.y + 36.0f) - 26.0f };
    DrawRectangleRounded(presetListRect, 0.08f, 4, (Color){ 15, 19, 28, 255 });
    DrawRectangleRoundedLinesEx(presetListRect, 0.08f, 4, 1.0f, Fade(WHITE, 0.1f));

    const float rowH = 24.0f;
    int totalMatches = 0;
    for (int i = 0; i < ctx->presetCount; i++) {
        const char* pname = GetPresetNameSafe(ctx, i);
        if (ContainsCaseInsensitive(TextFormat("%03d %s", i, pname), ctx->searchQuery)) {
            totalMatches++;
        }
    }

    BeginScissorMode((int)presetListRect.x + 2, (int)presetListRect.y + 2, (int)presetListRect.width - 10, (int)presetListRect.height - 4);
    int curMatch = 0;
    for (int i = 0; i < ctx->presetCount; i++) {
        const char* pname = GetPresetNameSafe(ctx, i);
        const char* rowLabel = TextFormat("%03d  %s", i, pname);
        if (!ContainsCaseInsensitive(rowLabel, ctx->searchQuery)) continue;

        float ry = presetListRect.y + curMatch * rowH - ctx->presetScrollY;
        curMatch++;
        if (ry + rowH < presetListRect.y || ry > presetListRect.y + presetListRect.height) continue;

        Rectangle itemRect = { presetListRect.x + 4.0f, ry + 1.0f, presetListRect.width - 14.0f, rowH - 2.0f };
        bool isCurrent = (i == targetPresetIdx);
        bool isHovered = CheckCollisionPointRec(mouse, presetListRect) && CheckCollisionPointRec(mouse, itemRect);

        if (isCurrent) {
            DrawRectangleRounded(itemRect, 0.2f, 4, (Color){ 32, 74, 108, 255 });
            DrawRectangleRoundedLinesEx(itemRect, 0.2f, 4, 1.0f, (Color){ 0, 220, 255, 255 });
        } else if (isHovered) {
            DrawRectangleRounded(itemRect, 0.2f, 4, (Color){ 30, 38, 56, 255 });
        }

        DrawText(rowLabel, (int)itemRect.x + 8, (int)itemRect.y + 5, 13,
                 isCurrent ? WHITE : (Color){ 200, 212, 232, 255 });
    }
    EndScissorMode();

    // 滚动条
    float contentH = totalMatches * rowH;
    if (contentH > presetListRect.height) {
        float trackH = presetListRect.height - 8.0f;
        float thumbH = fmaxf(24.0f, trackH * (presetListRect.height / contentH));
        float maxScroll = contentH - presetListRect.height;
        float ratio = (maxScroll > 0.0f) ? (ctx->presetScrollY / maxScroll) : 0.0f;
        float thumbY = presetListRect.y + 4.0f + (trackH - thumbH) * ratio;
        DrawRectangleRounded((Rectangle){ presetListRect.x + presetListRect.width - 6.0f, thumbY, 4.0f, thumbH },
                             0.5f, 2, (Color){ 90, 185, 235, 180 });
    }

    if (totalMatches == 0) {
        DrawText("No matching presets", (int)presetListRect.x + 16, (int)presetListRect.y + 18, 13, (Color){ 130, 140, 160, 255 });
    }

    DrawText("Click any preset to lock immediately | Click bottom piano to audition | ESC close",
             (int)rightX, (int)(panel.y + panel.height - 20.0f), 11, (Color){ 130, 145, 170, 255 });
}

static void DrawPlaylistPanel(const AppContext* ctx) {
    if (!ctx->showPlaylistPanel) return;

    Rectangle panel = GetPlaylistPanelRect();
    Vector2 mouse = GetMousePosition();

    DrawRectangleRounded((Rectangle){ panel.x + 4, panel.y + 4, panel.width, panel.height }, 0.04f, 8, Fade(BLACK, 0.55f));
    DrawRectangleRounded(panel, 0.04f, 8, (Color){ 13, 17, 27, 236 });
    DrawRectangleRoundedLinesEx(panel, 0.04f, 8, 1.5f, (Color){ 105, 225, 175, 180 });

    DrawText(TextFormat("PLAYLIST (%d)", ctx->playlistCount), (int)panel.x + 14, (int)panel.y + 13, 15, (Color){ 135, 245, 190, 255 });
    Rectangle btnOpen  = { panel.x + panel.width - 102.0f, panel.y + 9.0f, 60.0f, 24.0f };
    Rectangle btnClose = { panel.x + panel.width - 36.0f,  panel.y + 9.0f, 24.0f, 24.0f };
    DrawHudButton(btnOpen, "OPEN", false, (Color){ 165, 185, 255, 255 }, mouse);
    DrawHudButton(btnClose, "X", false, (Color){ 255, 90, 90, 255 }, mouse);
    DrawLine((int)panel.x + 10, (int)panel.y + 37, (int)(panel.x + panel.width - 10), (int)panel.y + 37, Fade(WHITE, 0.12f));

    float ctrlY = panel.y + 42.0f;
    Rectangle btnPrev  = { panel.x + 12.0f, ctrlY, 32.0f, 24.0f };
    Rectangle btnNext  = { panel.x + 48.0f, ctrlY, 32.0f, 24.0f };
    Rectangle btnMode  = { panel.x + 86.0f, ctrlY, 174.0f, 24.0f };
    Rectangle btnClear = { panel.x + panel.width - 82.0f, ctrlY, 70.0f, 24.0f };

    DrawHudButton(btnPrev, "<", false, (Color){ 0, 210, 255, 255 }, mouse);
    DrawHudButton(btnNext, ">", false, (Color){ 0, 210, 255, 255 }, mouse);

    const char* modeText = "MODE: LIST LOOP";
    Color modeCol = (Color){ 110, 225, 255, 255 };
    if (ctx->playMode == PLAY_SINGLE_LOOP) {
        modeText = "MODE: SINGLE LOOP";
        modeCol = (Color){ 255, 195, 75, 255 };
    } else if (ctx->playMode == PLAY_SHUFFLE) {
        modeText = "MODE: SHUFFLE";
        modeCol = (Color){ 235, 130, 255, 255 };
    }
    DrawHudButton(btnMode, modeText, true, modeCol, mouse);
    DrawHudButton(btnClear, "CLEAR", false, (Color){ 255, 120, 90, 255 }, mouse);

    Rectangle listRect = { panel.x + 12.0f, ctrlY + 32.0f, panel.width - 24.0f,
                           panel.y + panel.height - (ctrlY + 32.0f) - 24.0f };
    DrawRectangleRounded(listRect, 0.04f, 4, (Color){ 15, 19, 28, 255 });
    DrawRectangleRoundedLinesEx(listRect, 0.04f, 4, 1.0f, Fade(WHITE, 0.1f));

    const float rowH = 26.0f;
    BeginScissorMode((int)listRect.x + 2, (int)listRect.y + 2, (int)listRect.width - 10, (int)listRect.height - 4);
    for (int i = 0; i < ctx->playlistCount; i++) {
        float ry = listRect.y + i * rowH - ctx->playlistScrollY;
        if (ry + rowH < listRect.y || ry > listRect.y + listRect.height) continue;

        Rectangle itemRect = { listRect.x + 4.0f, ry + 1.0f, listRect.width - 14.0f, rowH - 2.0f };
        bool isPlaying = (i == ctx->playlistIndex);
        bool hoverRow = CheckCollisionPointRec(mouse, listRect) && CheckCollisionPointRec(mouse, itemRect);

        if (isPlaying) {
            DrawRectangleRounded(itemRect, 0.2f, 4, (Color){ 26, 62, 86, 255 });
            DrawRectangleRoundedLinesEx(itemRect, 0.2f, 4, 1.0f, (Color){ 0, 225, 255, 255 });
        } else if (hoverRow) {
            DrawRectangleRounded(itemRect, 0.2f, 4, (Color){ 28, 36, 52, 255 });
        }

        const char* prefix = isPlaying ? ">" : TextFormat("%02d", i + 1);
        DrawText(prefix, (int)itemRect.x + 6, (int)itemRect.y + 6, 12,
                 isPlaying ? (Color){ 0, 235, 255, 255 } : (Color){ 125, 140, 165, 255 });

        Rectangle btnDel = { listRect.x + listRect.width - 32.0f, ry + 3.0f, 22.0f, rowH - 6.0f };
        bool hoverDel = CheckCollisionPointRec(mouse, listRect) && CheckCollisionPointRec(mouse, btnDel);
        if (hoverDel) {
            DrawRectangleRounded(btnDel, 0.3f, 3, Fade(RED, 0.35f));
        }
        DrawText("x", (int)btnDel.x + 7, (int)btnDel.y + 3, 12, hoverDel ? WHITE : (Color){ 140, 150, 170, 255 });
    }
    EndScissorMode();

    // 每行歌曲名独立 Scissor（避免嵌套）
    for (int i = 0; i < ctx->playlistCount; i++) {
        float ry = listRect.y + i * rowH - ctx->playlistScrollY;
        if (ry + rowH < listRect.y || ry > listRect.y + listRect.height) continue;
        float clipTop = fmaxf(listRect.y + 2.0f, ry);
        float clipBot = fminf(listRect.y + listRect.height - 2.0f, ry + rowH);
        if (clipBot <= clipTop) continue;

        bool isPlaying = (i == ctx->playlistIndex);
        BeginScissorMode((int)listRect.x + 30, (int)clipTop, (int)listRect.width - 68, (int)(clipBot - clipTop));
        DrawText(ctx->playlist[i].name, (int)listRect.x + 32, (int)ry + 7, 13,
                 isPlaying ? WHITE : (Color){ 200, 212, 232, 255 });
        EndScissorMode();
    }

    float contentH = ctx->playlistCount * rowH;
    if (contentH > listRect.height) {
        float trackH = listRect.height - 8.0f;
        float thumbH = fmaxf(24.0f, trackH * (listRect.height / contentH));
        float maxScroll = contentH - listRect.height;
        float ratio = (maxScroll > 0.0f) ? (ctx->playlistScrollY / maxScroll) : 0.0f;
        float thumbY = listRect.y + 4.0f + (trackH - thumbH) * ratio;
        DrawRectangleRounded((Rectangle){ listRect.x + listRect.width - 6.0f, thumbY, 4.0f, thumbH },
                             0.5f, 2, (Color){ 105, 225, 175, 180 });
    }

    if (ctx->playlistCount == 0) {
        DrawText("Playlist empty - click OPEN [O] or drop MIDI", (int)listRect.x + 16, (int)listRect.y + 18, 12, (Color){ 130, 140, 160, 255 });
    }

    DrawText("Click track to play | [/] Prev/Next | L Mode | P Close",
             (int)panel.x + 14, (int)(panel.y + panel.height - 19.0f), 11, (Color){ 130, 145, 170, 255 });
}

static void DrawFileBrowser(const AppContext* ctx) {
    if (!ctx->showFileBrowser) return;

    // 柔和遮罩背景
    DrawRectangle(0, (int)HUD_HEIGHT, SCREEN_WIDTH, (int)(SCREEN_HEIGHT - HUD_HEIGHT), Fade(BLACK, 0.45f));

    Rectangle modal = GetFileBrowserRect();
    Vector2 mouse = GetMousePosition();

    DrawRectangleRounded((Rectangle){ modal.x + 5, modal.y + 5, modal.width, modal.height }, 0.03f, 8, Fade(BLACK, 0.65f));
    DrawRectangleRounded(modal, 0.03f, 8, (Color){ 14, 18, 29, 244 });
    DrawRectangleRoundedLinesEx(modal, 0.03f, 8, 1.5f, (Color){ 140, 180, 255, 200 });

    DrawText("OPEN MIDI / FOLDER / SOUNDFONT", (int)modal.x + 14, (int)modal.y + 13, 15, (Color){ 165, 205, 255, 255 });
    Rectangle btnClose = { modal.x + modal.width - 38.0f, modal.y + 9.0f, 26.0f, 24.0f };
    DrawHudButton(btnClose, "X", false, (Color){ 255, 90, 90, 255 }, mouse);
    DrawLine((int)modal.x + 10, (int)modal.y + 37, (int)(modal.x + modal.width - 10), (int)modal.y + 37, Fade(WHITE, 0.12f));

    // 目录导航行：[..] + 盘符 + 当前路径
    float barY = modal.y + 42.0f;
    Rectangle btnUp = { modal.x + 12.0f, barY, 44.0f, 24.0f };
    DrawHudButton(btnUp, "..", false, (Color){ 0, 210, 255, 255 }, mouse);

    float pathX = btnUp.x + btnUp.width + 8.0f;
#ifdef _WIN32
    for (int i = 0; i < ctx->availableDriveCount; i++) {
        Rectangle dBtn = { pathX, barY, 26.0f, 24.0f };
        bool isCurDrive = (toupper((unsigned char)ctx->browserDir[0]) == ctx->availableDrives[i] && ctx->browserDir[1] == ':');
        DrawHudButton(dBtn, TextFormat("%c:", ctx->availableDrives[i]), isCurDrive, (Color){ 0, 210, 255, 255 }, mouse);
        pathX += 30.0f;
    }
    pathX += 4.0f;
#endif

    Rectangle pathBox = { pathX, barY, modal.x + modal.width - 12.0f - pathX, 24.0f };
    DrawRectangleRounded(pathBox, 0.2f, 4, (Color){ 20, 25, 38, 255 });
    DrawRectangleRoundedLinesEx(pathBox, 0.2f, 4, 1.0f, Fade(WHITE, 0.12f));
    BeginScissorMode((int)pathBox.x + 6, (int)pathBox.y, (int)pathBox.width - 12, (int)pathBox.height);
    DrawText(ctx->browserDir, (int)pathBox.x + 8, (int)pathBox.y + 6, 12, (Color){ 200, 215, 238, 255 });
    EndScissorMode();

    // 操作栏：递归开关 + 导入当前文件夹 + 统计提示
    float actionY = barY + 30.0f;
    Rectangle btnSubdirs = { modal.x + 12.0f, actionY, 134.0f, 24.0f };
    Rectangle btnImportFolder = { btnSubdirs.x + btnSubdirs.width + 8.0f, actionY, 182.0f, 24.0f };
    DrawHudButton(btnSubdirs, ctx->browserRecursive ? "SUBDIRS: ON" : "SUBDIRS: OFF",
                  ctx->browserRecursive, (Color){ 255, 195, 75, 255 }, mouse);
    const char* importLabel = ctx->browserRecursive
                                  ? "IMPORT ALL (SUBDIRS)"
                                  : TextFormat("IMPORT FOLDER (%d)", ctx->browserFolderMidiCount);
    DrawHudButton(btnImportFolder, importLabel, ctx->browserFolderMidiCount > 0 || ctx->browserRecursive,
                  (Color){ 105, 235, 175, 255 }, mouse);

    DrawText("Click [DIR] to enter | [.mid] appends & plays | [.sf2] swaps SoundFont",
             (int)(btnImportFolder.x + btnImportFolder.width + 12.0f), (int)actionY + 6, 12, (Color){ 145, 160, 185, 255 });

    // 文件列表区域
    Rectangle listRect = { modal.x + 12.0f, actionY + 32.0f, modal.width - 24.0f,
                           modal.y + modal.height - (actionY + 32.0f) - 26.0f };
    DrawRectangleRounded(listRect, 0.03f, 4, (Color){ 15, 19, 28, 255 });
    DrawRectangleRoundedLinesEx(listRect, 0.03f, 4, 1.0f, Fade(WHITE, 0.1f));

    const float rowH = 26.0f;
    BeginScissorMode((int)listRect.x + 2, (int)listRect.y + 2, (int)listRect.width - 10, (int)listRect.height - 4);
    for (int i = 0; i < ctx->browserEntryCount; i++) {
        float ry = listRect.y + i * rowH - ctx->browserScrollY;
        if (ry + rowH < listRect.y || ry > listRect.y + listRect.height) continue;

        const BrowseEntry* e = &ctx->browserEntries[i];
        Rectangle itemRect = { listRect.x + 4.0f, ry + 1.0f, listRect.width - 14.0f, rowH - 2.0f };
        bool hovered = CheckCollisionPointRec(mouse, listRect) && CheckCollisionPointRec(mouse, itemRect);
        bool isCurMid = (e->kind == BROWSE_MID && PathsEqual(e->path, ctx->currentMidPath));

        if (isCurMid) {
            DrawRectangleRounded(itemRect, 0.2f, 4, (Color){ 26, 62, 86, 255 });
            DrawRectangleRoundedLinesEx(itemRect, 0.2f, 4, 1.0f, (Color){ 0, 220, 255, 255 });
        } else if (hovered) {
            DrawRectangleRounded(itemRect, 0.2f, 4, (Color){ 30, 38, 56, 255 });
        }

        const char* tag = "[DIR]";
        Color tagCol = (Color){ 255, 205, 85, 255 };
        if (e->kind == BROWSE_MID) {
            tag = "[MID]";
            tagCol = (Color){ 105, 235, 175, 255 };
        } else if (e->kind == BROWSE_SF2) {
            tag = "[SF2]";
            tagCol = (Color){ 135, 215, 255, 255 };
        }
        DrawText(tag, (int)itemRect.x + 8, (int)itemRect.y + 6, 12, tagCol);
        DrawText(e->name, (int)itemRect.x + 54, (int)itemRect.y + 6, 13,
                 isCurMid ? WHITE : (Color){ 210, 220, 238, 255 });
    }
    EndScissorMode();

    float contentH = ctx->browserEntryCount * rowH;
    if (contentH > listRect.height) {
        float trackH = listRect.height - 8.0f;
        float thumbH = fmaxf(24.0f, trackH * (listRect.height / contentH));
        float maxScroll = contentH - listRect.height;
        float ratio = (maxScroll > 0.0f) ? (ctx->browserScrollY / maxScroll) : 0.0f;
        float thumbY = listRect.y + 4.0f + (trackH - thumbH) * ratio;
        DrawRectangleRounded((Rectangle){ listRect.x + listRect.width - 6.0f, thumbY, 4.0f, thumbH },
                             0.5f, 2, (Color){ 140, 180, 255, 190 });
    }

    if (ctx->browserEntryCount == 0) {
        DrawText("No subdirectories, MIDI, or SoundFont files here",
                 (int)listRect.x + 16, (int)listRect.y + 18, 13, (Color){ 130, 140, 160, 255 });
    }

    DrawText("Wheel to scroll | Click outside or press ESC to close",
             (int)modal.x + 14, (int)(modal.y + modal.height - 19.0f), 11, (Color){ 130, 145, 170, 255 });
}

// ============================================================================
// 主入口
// ============================================================================

int main(int argc, char** argv) {
    const char* sf2Path = (argc > 1) ? argv[1] : "TimGM6mb.sf2";
    int midiArgCount = (argc > 2) ? (argc - 2) : 0;
    char** midiArgs = (argc > 2) ? &argv[2] : NULL;

    AppContext app = {0};
    if (!InitAppContext(&app, sf2Path, midiArgCount, midiArgs)) {
        return 1;
    }
    g_AudioCtx = &app;

    InitWindow(SCREEN_WIDTH, SCREEN_HEIGHT, "MIDI Waterfall Visualizer Pro");
    SetExitKey(KEY_NULL);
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
        DrawBackgroundGrid(&app);
        DrawWaterfallAndParticles(&app);
        DrawPianoKeyboard(&app);
        DrawHudAndSeekBar(&app, seekBarRect, isHoverSeek, dt);
        DrawPlaylistPanel(&app);
        DrawTimbrePanel(&app);
        DrawFileBrowser(&app);
        EndDrawing();
    }

    g_AudioCtx = NULL;
    UnloadAudioStream(stream);
    CloseAudioDevice();
    CloseWindow();
    CleanupAppContext(&app);
    return 0;
}