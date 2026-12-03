# MIDI Waterfall Visualizer Pro

![图片描述](./images/image.png)

一个基于 **C 语言** 与 **raylib** 构建的单文件轻量级 **MIDI 音乐合成器与钢琴瀑布流可视化器**。无需依赖任何系统级外部音色服务，内置波表合成引擎，支持实时音画同步、拖放热切换音色与乐曲、鼠标交互弹奏以及粒子发光特效。

---

## 核心特性

* **零依赖单文件架构**：主程序全部逻辑与纯 raylib 即时模式 UI 均实现于单个源文件 [`src/visualizer.c`](src/visualizer.c) 中，除 `raylib` 外仅依赖纯头文件库 `tsf.h`（TinySoundFont）与 `tml.h`（TinyMidiLoader）。
* **多轨 SoundFont 波表合成**：完整解析标准 `.mid` 事件（音符开关、力度、弯音轮、控制器、多通道乐器切换及第 10 通道打击乐鼓组），实时渲染 44.1kHz 32 位浮点立体声输出。
* **经典下落式 Synthesia 与双模式水晶瀑布流**：
  * **双视图热切换**：默认进入**经典下落式 Synthesia 视图**（预解析全曲音符起止时间与变速节拍/小节参考线），保留原**向上生长瀑布流**，支持快捷键 `M` 或 HUD 按钮实时切换（`FALLING / RISING`）。
  * **三层立体「水晶玻璃渐变光条」**（统一应用于下落与上升双模式）：
    * **底层外发光晕**：在 `BLEND_ADDITIVE` 合批通道下外扩柔光消边，撞击键盘线时爆发增亮。
    * **中层色相微偏移玻璃主体 + 切面描边**：基于 `rlgl.h` 实现真圆角纵向丝滑渐变（底部明亮折射 → 顶部深邃色相偏移半透尾端）并叠加 `1px` 高亮玻璃反光边框。
    * **顶层中央渐变灯芯 + 底部起音亮斑**：光条中央保留底部亮、顶部渐隐的白色细灯芯，底端常驻 `4~6px` 纯白圆角起音端盖，并随 MIDI 力度（Velocity）与同键 `2px` 连奏微间隙展现精致颗粒感。
  * **88 键立体钢琴键盘**（MIDI 键号 21 ~ 108），支持物理下沉按压反馈、余晖衰减与可调下落视野窗口（`[-]` / `[=]`，默认 `2.5s`）。
  * **16 通道独立配色与分层显示**：白键音符按 16 通道独立着色，黑键音符采用同通道高饱和深宝石水晶变体消除发灰感；静音/非独奏声部显示为低透明度暗色玻璃虚影。
  * **叠加混合（Additive Blend）粒子特效**：琴键触发瞬间迸发扩散能量波纹（Ripple）与带重力抛物线轨迹的火花微粒（Spark），搭配实时频谱示波器与 `tsf_active_voice_count()` 复音能量条。
* **UI 实时乐器音色锁定/替换与混音器**：
  * **可折叠半透明悬浮面板**：按 `Tab` / `I`、点击 HUD `TIMBRE [I]` 按钮或直接点击 HUD 左侧 16 通道微型色块即可打开并定位到对应通道，不遮挡底部 88 键钢琴。
  * **单通道 & 全局替换**：支持 `CH 1 ~ 16` 单通道独立音色替换锁定（`[L]`）、静音（`[M]`）、独奏（`[S]`），以及一键全局替换全部旋律通道（自动跳过 `CH 10` 鼓组）和一键重置（`RESET ALL`）。
  * **SF2 音色检索与智能热切换**：滚轮浏览当前 `.sf2` 完整音色列表，支持关键词实时搜索过滤，点击即生效并自动锁定；拖放新 `.mid` 时保留当前锁定，拖放新 `.sf2` 时自动重置全部锁定。
* **MIDI 播放列表与自绘文件/文件夹浏览器**：
  * **左侧可折叠抽屉面板**：按 `P` 或点击 HUD `LIST [P]` 按钮展开（可与右侧音色面板同时使用，互不遮挡），支持滚轮滚动、鼠标点击切歌、单项删除与清空列表。
  * **三种播放模式与自动连播**：默认**列表顺序循环（LIST LOOP）**，支持按 `L` 或点击 HUD 按钮在 **列表循环 → 单曲循环（SINGLE LOOP）→ 随机切歌（SHUFFLE）** 间切换；曲终自动根据当前模式切换下一首（`[` / `]` 手动切换上/下一首）。
  * **应用内纯 raylib 文件浏览器**：按 `O` 或点击 HUD `OPEN [O]` / 面板 `OPEN` 按钮打开，风格与主界面统一且浏览时不冻结动画；支持目录跳转（`[..]` / Windows 盘符快捷切换）、点选单个 `.mid`/`.midi`（追加去重并播放）、点选 `.sf2` 热换音色库，以及一键**导入当前文件夹**（可选包含子目录，按文件名排序替换列表）。
* **全功能交互体验**：
  * **拖放与命令行批加载**：支持直接将单个 `.mid`、`.sf2` 或整个文件夹拖入窗口，或在命令行传入目录 / 多个 `.mid` 路径。
  * **鼠标实时试听弹琴**：点击或按住鼠标左键在底部琴键滑奏（Glissando），自动跟随当前选中通道或全局锁定音色发声并触发粒子特效。
  * **可交互进度条与播放控制**：支持鼠标点击/拖拽进度条任意跳转（Seek）、倍速练琴（保持音高不变）与音量调节。

---

## 快捷键与交互说明

| 按键 / 操作 | 功能 |
| :--- | :--- |
| `Space` | 暂停 / 继续播放 |
| `←` / `→` | 快退 / 快进 5 秒 |
| `↑` / `↓` | 提高 / 降低主音量 |
| `1` / `2` / `3` | 切换倍速（`0.5x` / `1.0x` / `1.5x`） |
| `L` 或 HUD 按钮 | 循环切换播放模式：**列表循环 → 单曲循环 → 随机切歌** |
| `[` / `]` | 切换上一首 / 下一首曲目 |
| `P` 或 HUD `LIST` | 打开 / 收起左侧 **MIDI 播放列表抽屉** |
| `O` 或 HUD `OPEN` | 打开应用内 **文件 / 文件夹浏览器** |
| `M` 或 HUD 按钮 | 切换 **经典下落式（FALLING）** / **向上瀑布流（RISING）** |
| `-` / `=` | 调慢 / 调快下落速度（调整前瞻窗口 `0.8s ~ 6.0s`） |
| `Tab` / `I` / HUD 通道色块 | 打开或收起右侧 **音色锁定与混音面板**（并定位到对应通道） |
| `ESC` | 关闭浏览器弹窗 / 退出搜索聚焦 / 关闭悬浮面板 |
| 鼠标点击 / 拖拽进度条 | 任意跳转播放进度 |
| 鼠标点击 / 滑奏底部钢琴 | 使用当前选中通道（或全局锁定）音色实时试听 |
| 拖入 `.mid` / 文件夹 / `.sf2` | 追加切播单曲、导入整目录至播放列表或热更换音色库 |

---

## 目录结构与依赖准备

在编译前，请确保项目目录下包含以下文件：

```text
├── src/visualizer.c   # 主程序源码（单文件模块化实现）
├── nob.c / nob.h      # 单文件构建脚本
├── tsf.h              # TinySoundFont 单头文件波表合成库
├── tml.h              # TinyMidiLoader 单头文件 MIDI 解析库
└── resources/         # 默认音色库 (.sf2) 与示例 MIDI (.mid)
```

### 一键下载依赖与默认音色库

```bash
# 下载 TinySoundFont 与 TinyMidiLoader 头文件
curl -O [https://raw.githubusercontent.com/schellingb/TinySoundFont/master/tsf.h](https://raw.githubusercontent.com/schellingb/TinySoundFont/master/tsf.h)
curl -O [https://raw.githubusercontent.com/schellingb/TinySoundFont/master/tml.h](https://raw.githubusercontent.com/schellingb/TinySoundFont/master/tml.h)

# 下载轻量级通用 SoundFont 音色库 (约 5.7 MB)
curl -L -o TimGM6mb.sf2 [https://raw.githubusercontent.com/musescore/MuseScore/master/share/sound/TimGM6mb.sf2](https://raw.githubusercontent.com/musescore/MuseScore/master/share/sound/TimGM6mb.sf2)
```

---

## 编译与运行


### nob 
可使用 c 单文件库 nob.h 提供的功能进行编译
```bash
# linux
$ cc -o nob nob.c
$ ./nob
./build/visualizer ./resources/TimGM6mb.sf2 ./resources/LightningStrikes.mid
# windows
$ cc -o nob.exe nob.c
$ ./nob.exe
./build/visualizer.exe ./resources/TimGM6mb.sf2 ./resources/LightningStrikes.mid
# 或直接加载整个目录到播放列表：
./build/visualizer.exe ./resources/TimGM6mb.sf2 ./resources/
```

### Linux (GCC)

需预先安装 `raylib` 开发库：

```bash
gcc visualizer.c -o visualizer -O2 -L. -lraylib -lGL -lm -lpthread -ldl -lrt -lX11
./build/visualizer ./resources/TimGM6mb.sf2 ./resources/LightningStrikes.mid
```

### Windows (MinGW-w64)

```bash
gcc visualizer.c -o visualizer.exe -L. -O2 -lraylib -lopengl32 -lgdi32 -lwinmm
./build/visualizer.exe ./resources/TimGM6mb.sf2 ./resources/LightningStrikes.mid
```

### macOS (Clang)

```bash
clang src/visualizer.c -o visualizer -O2 -L. -lraylib -framework OpenGL -framework Cocoa -framework IOKit -framework CoreVideo
./visualizer ./resources/TimGM6mb.sf2 ./resources/LightningStrikes.mid
```