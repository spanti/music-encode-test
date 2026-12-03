# MIDI Waterfall Visualizer Pro

一个基于 **C 语言** 与 **raylib** 构建的单文件轻量级 **MIDI 音乐合成器与钢琴瀑布流可视化器**。无需依赖任何系统级外部音色服务，内置波表合成引擎，支持实时音画同步、拖放热切换音色与乐曲、鼠标交互弹奏以及粒子发光特效。

---

## 核心特性

* **零依赖单文件架构**：除 `raylib` 外，仅依赖两个纯头文件库 `tsf.h`（TinySoundFont）与 `tml.h`（TinyMidiLoader），单文件即可直接编译。
* **多轨 SoundFont 波表合成**：完整解析标准 `.mid` 事件（音符开关、力度、弯音轮、控制器、多通道乐器切换及第 10 通道打击乐鼓组），实时渲染 44.1kHz 32 位浮点立体声输出。
* **Synthesia 风格实时瀑布流与特效**：
  * **88 键立体钢琴键盘**（MIDI 键号 21 ~ 108），支持物理下沉按压反馈与余晖衰减。
  * **霓虹瀑布流光条**，搭配八度辅助网格线（`C1` ~ `C8`）。
  * **叠加混合（Additive Blend）粒子特效**：琴键触发瞬间迸发扩散能量波纹（Ripple）与带重力抛物线轨迹的火花微粒（Spark）。
  * **实时复音能量条**：基于 `tsf_active_voice_count()` 动态展示当前并发发声的复音数量。
* **全功能交互体验**：
  * **拖放热切换**：直接将本地的 `.mid` / `.midi` 或 `.sf2` 文件拖入窗口即可无缝切换乐曲或实时更换音色库。
  * **鼠标虚拟弹琴**：支持直接点击或按住鼠标左键在屏幕琴键上滑奏（Glissando）发声并触发视觉特效。
  * **可交互进度条与播放控制**：支持鼠标点击/拖拽进度条任意跳转（Seek）、倍速练琴（保持音高不变）、音量调节与单曲循环。

---

## 目录结构与依赖准备

在编译前，请确保项目目录下包含以下文件：

```text
├── visualizer.c       # 主程序源码（单文件模块化实现）
├── tsf.h              # TinySoundFont 单头文件波表合成库
├── tml.h              # TinyMidiLoader 单头文件 MIDI 解析库
├── TimGM6mb.sf2       # 默认通用 MIDI 音色库（或任意自定义 .sf2 文件）
└── song.mid           # 默认播放的 MIDI 乐谱文件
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
clang visualizer.c -o visualizer -O2 -L. -lraylib -framework OpenGL -framework Cocoa -framework IOKit -framework CoreVideo
./build/visualizer ./resources/TimGM6mb