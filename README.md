<p align="center"><img src="assets/sing.png" width="88" alt="Sing"></p>

# Sing · 人声监听

Windows x64 低延迟练歌耳返工具。戴上带麦克风的耳机，既可以听原声，也可以边唱边加 VST3 效果器。程序使用 C++20 和 WASAPI，无需安装任何插件。

**[下载最新版 Sing.exe（Windows x64，免安装）](https://github.com/TongYee325/Sing/releases/latest/download/Sing.exe)** · [发行说明与 SHA-256 校验值](https://github.com/TongYee325/Sing/releases/latest)

![直通界面](assets/direct.png)

## 开始练歌

直接下载上方的 Sing.exe 即可运行。当前版本未做代码签名。需要自行编译时请参阅[从源码构建](#从源码构建)。

1. 戴好耳机，先调低音量。打开 Sing.exe，确认输入输出属于同一副耳机。部分 USB 耳机在 Windows 中显示为「扬声器」。
2. 边放伴奏边练歌，使用默认共享模式。只练人声可以试试独占极速。
3. 点「开始耳返」，轻声说话，确认电平有变化再调音量。窗口内按 Esc 停止。换设备或模式前先停止。
4. 若断流次数持续增加，试试独占均衡或共享稳定模式。若听到双重回声，检查 Windows「侦听此设备」或其他软件的麦克风监听。

启动时耳返停止，音量为 25%，效果链为空。Sing 不录音、不上传音频。第三方插件自行管理授权和网络连接。

| 音频模式 | 适用情景 |
| --- | --- |
| 共享 | 尝试设备支持的最短共享周期，可与其他软件同时播放 |
| 独占 · 极速 | 申请约 3 ms 周期，优先降低延迟 |
| 独占 · 均衡 | 申请约 6 ms 周期，给插件留更多处理时间 |
| 共享 · 稳定优先 | 使用设备默认周期，额外预留一块缓冲 |

独占会占用输入和输出，需要设备支持对应采样率的 16 位 PCM。界面显示设备处理周期和启用插件报告的额外延迟。实际端到端延迟还受硬件和排队影响。Delay 设置的回声时间与处理延迟也有区别。

## 组合效果链

![四个选装效果器示例](Sing.png)

点「＋ 添加插件」按目录选择已安装的 VST3，或按 Ctrl+O 从文件添加。菜单每次打开时列出系统和当前用户的标准 VST3 目录。只枚举文件名，选中后才加载。对于目录包，可在菜单直接选择，或进入包内的 Contents/x86_64-win 选择同名文件。

- 最多六个插槽，按从上到下的顺序处理。可以先降噪和均衡，再加混响和延迟。
- 点名称打开原厂面板，关面板仍保留处理。左侧开关旁通单个插件，↑ ↓ 排序，× 移除。「全部旁通」会保留每个插槽的设置，便于对比干声。
- 监听中可修改效果链，下一块音频开始时切换，无需重启设备。切换高延迟效果器可能有瞬间跳变，混响尾音可能中断。
- 截图中的插件均为独立安装的示例。本项目不附带第三方音频插件或授权。

**仅加载可信的 Windows x64 VST3 效果器。** 插件和宿主在同一进程。常规加载失败时原链路仍保留，插件本身崩溃或卡死仍会影响宿主。列表可能包含乐器。当前支持 32 位浮点、单声道或立体声对称主总线，附加总线关闭。多效果器模块使用首个可创建的音频类。暂不支持 VST2、AU、CLAP、MIDI 乐器或外部侧链。

取麦克风第一声道。立体声效果器的左右声道分别传到下一级。单声道效果器先将左右声道平均，再把输出送到两侧，建议放在空间类效果之前。

### 可选的本地参数

在程序旁放置 `Sing.local.ini` 可以指定某款插件的初始参数。节名使用不含扩展名的插件文件名，键使用插件报告的参数名，值为 0 到 1 的归一化数值。可使用 ASCII 或带 BOM 的 UTF-16 LE。配置不会自动加载插件，不保存整条效果链。

例如，使用以下配置，手动添加 RX 12 Spectral De-noise 时会选择最短 FFT、简单质量并关闭自适应学习和多分辨率。

```ini
[RX 12 Spectral De-noise]
Quality=0
Adaptive learning=0
FFT size=0
Multi-resolution=0
```

开始监听后在插件中点 Learn，安静几秒采集底噪，再次点 Learn 结束。若声音发闷，可以降低 Reduction。

## 从源码构建

在 Windows 11 x64 上安装 Visual Studio 2022 Build Tools 的「使用 C++ 的桌面开发」工作负载及 Windows SDK，运行 `build.cmd` 生成 Sing.exe。图标嵌入程序。VST3 接口头文件随项目提供。

### 离线测试

在项目目录用 PowerShell 执行以下命令。测试不打开音频流，结果写入当前目录的 Sing-test.txt，退出码 0 表示通过。

```powershell
$p = Start-Process .\Sing.exe -ArgumentList '--test' -WindowStyle Hidden -PassThru -Wait
$p.ExitCode
Get-Content .\Sing-test.txt
```

在 --test 后追加一个或多个带引号的 VST3 路径可检查插件串联。路径前加 --editors 可同时测试隐藏加载插件面板。测试使用 48 kHz 合成信号，个别插件仍可能弹出授权窗口。

### 扩展接口

| 文件 | 职责 |
| --- | --- |
| [rack.hpp](rack.hpp) | 通用 Effect 接口、插槽状态、效果链切换和回收 |
| [vst3.hpp](vst3.hpp) | VST3 模块加载、总线协商、参数传递、处理及面板 |
| [audio.hpp](audio.hpp) 和 [devices.hpp](devices.hpp) | WASAPI、音频线程、立体声缓冲和设备时钟偏差修正 |
| [ui.hpp](ui.hpp) | 原生界面、插件选择和操作 |
| [diagnostics.hpp](diagnostics.hpp) | 合成信号、路由和并发切换测试 |

现有 VST3 直接安装后选择即可。要扩展其他格式，可在 C++ 中实现 `Effect`，通过 `Rack::append` 接入。UI 线程创建实例、准备采样率、打开面板并发布新顺序。音频线程在块边界切换快照，调用 `processing` 和 `process`。每块最多 1024 帧，左右两条浮点缓冲原地处理。音频线程确认新快照后，旧快照才在 UI 线程释放。

## 许可证

Sing 采用 [MIT 许可证](LICENSE)。随项目提供的 [Steinberg VST3 接口](https://github.com/steinbergmedia/vst3_pluginterfaces) 保留其[原始版权声明和 MIT 许可证](deps/pluginterfaces/LICENSE.txt)。用户自行安装的第三方插件遵循各自的许可条款。
