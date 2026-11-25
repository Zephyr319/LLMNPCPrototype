# Pixel Streaming 浏览器演示

2026-11-24。当前阶段：用户已确认本机问题修复，并确认手机关闭 Wi-Fi 后能通过临时公网入口看到游戏并点击操作。
音频、手机输入法和长时间回归未单独确认；当前仍由本机 GPU 运行，云端部署尚未完成。

## 当前最短启动方式（已经安装好本机依赖）

临时外网测试（2026-11-24 用户确认手机移动网络画面与点击通过）：关闭旧测试实例后先运行
`Tools/Start-PixelStreamingLocal.ps1 -EnableStun -Run`，再运行
`Tools/Start-PixelStreamingTunnel.ps1 -Run`。后者输出临时 HTTPS 地址和停止 PID。
Cloudflare 客户端位于 `Saved/PixelStreamingTools/cloudflared.exe`。无需账户或付费；
链接只在隧道进程存活时有效，每次启动可能变化。拿到链接的人可以尝试控制游戏，测试后关闭。
隧道负责网页与信令，STUN 只负责地址发现，没有 TURN 视频中继；手机必须关闭 Wi-Fi 测试。
当前仅允许一个播放器，测试手机前先关闭电脑上的播放器标签页。不要把临时地址当成正式提交链接。

在项目根目录 PowerShell 执行。若本次服务仍在运行，直接打开网页，不要重复启动。

```powershell
.\Tools\Start-PixelStreamingLocal.ps1 -Run
```

打开 http://127.0.0.1:8080 。结束时按脚本输出的两个 PID 关闭游戏和服务；不要使用旧会话 PID。
日志在 `Saved/PixelStreaming/`。只关闭网页不会关闭游戏，NPC 仍可能自动调用模型。

首次离屏运行发生 VRM4U 文件拖入处理器崩溃。启动器现在仅对串流进程覆盖
`bDropVRMFileEnable=False`，不改变角色资源或普通游戏配置，不需要重打包。
已确认修正后餐厅地图加载和 DefaultStreamer 注册；网页需要刷新后复测。

用户已选云端 GPU、免费试用且不得自动转付费，目前无云账号。面试为 2026-11-27，提交截止按提前两天为 2026-11-25。候选 Arcware 公开价格页列出 15 天、60 分钟、10 GB 包体且不要求信用卡；需在账户控制台核对 UE5.7 支持、包体和密钥配置，再决定上传。免费时长不是无限在线演示额度。链接 https://www.arcware.com/pricing 。

## 已准备

- 项目启用 UE 5.7 自带的 `PixelStreaming2`，未启用旧版插件。
- `Tools/Start-PixelStreamingDemo.ps1`：默认只预览命令；加 `-Run` 才运行。
- 默认使用现有咖啡馆地图，1280×720、离屏渲染。日志在 `Saved/PixelStreaming/`。
- 不改研究评分、提示词、蓝图或已有实验结果。无 Git 提交。

## 本机验证（用户执行编译和游戏运行）

1. 保存编辑器工作并关闭编辑器。按 AGENTS.md 编译：

```powershell
& 'F:\UE_5.7\Engine\Binaries\DotNET\UnrealBuildTool\UnrealBuildTool.exe' LLMNPCPrototypeEditor Win64 Development -Project=F:\ue5\LLMNPCPrototype\LLMNPCPrototype.uproject -WaitMutex -NoHotReloadFromIDE
```

2. 将官方 PixelStreamingInfrastructure 的 **UE5.7** 分支放在独立目录，例如项目的 `Saved/PixelStreamingInfrastructure`（该目录不入库）。不要使用其他 UE 版本的基础设施。

```powershell
git clone --depth 1 --branch UE5.7 https://github.com/EpicGamesExt/PixelStreamingInfrastructure.git Saved/PixelStreamingInfrastructure
```

3. 按该分支 README 安装/构建信令服务器及播放器。官方入口如下，首次会下载和构建依赖；保持终端运行。若缺 Node/npm，依照该分支要求安装，不使用随机版本替代。

```powershell
& .\Saved\PixelStreamingInfrastructure\SignallingWebServer\platform_scripts\cmd\start.bat --publicip 127.0.0.1 -- --player_port 8080 --streamer_port 8888 --streamer_host 127.0.0.1 --sfu_host 127.0.0.1
```

官方脚本的服务参数前必须加 `--`，没有 `--dev` 选项。当前机器已完成 setup 和服务构建，
建议使用上方项目启动脚本（不启动 TURN/STUN）。参考 HTTP 服务可能监听全部网卡，
本阶段未修改防火墙，也不要配置公网端口转发。

4. 在项目根目录的另一个 PowerShell 中预览，再启动：

```powershell
.\Tools\Start-PixelStreamingDemo.ps1
.\Tools\Start-PixelStreamingDemo.ps1 -Run
```

5. 在运行 UE 的同一台机器打开 `http://127.0.0.1:8080`，进入播放器，检查：画面、鼠标/键盘、顾客文本输入、日文/中文输入法、NPC 回应、音频、断线后重连。先验证文本交互；远端麦克风与现有语音识别链路需要额外验证。

`OPENAI_API_KEY` 必须存在于启动 UE 的进程环境中；脚本不打印或保存密钥。NPC 正常游玩可能自动调用模型。VOICEVOX 默认访问运行 UE 那台机器上的 `127.0.0.1:50021`，有画面不代表语音服务已部署。

## 打包与公网（待后续完成）

- Win64 包已于 2026-11-24 成功生成在项目根目录 `Windows/`；当前本机验证使用该包，不依赖编辑器。
- 打包后可用 `-Executable '完整路径\LLMNPCPrototype.exe' -Run` 复用启动脚本。
- 选择本机常驻或云 GPU 主机，配置 HTTPS、信令及 WebRTC 所需的 STUN/TURN。普通网页隧道不等于媒体连接已打通。
- 公网前明确访客控制权、访问验证、模型调用额度和会话重置方式，避免不同访客共享同一角色互相操作。
- 用手机蜂窝网络或另一外部网络实际测试后，才把 URL 作为提交链接；localhost 不是外部可访问地址。

## 验证记录

- 静态准备：插件描述、地图配置、LLM 环境变量来源已检查；脚本语法与预览另记 CURRENT_TASK。
- 启动脚本已通过 PowerShell 语法检查与默认预览；项目 JSON 和目标 diff 空白检查通过。没有启动 UE。
- 编译：未执行，用户负责。
- 打包：用户执行，已核对 AutomationTool ExitCode=0。Standalone：用户报告测试完成，细项未报告。
- 串流：修正离屏启动崩溃后，地图加载及信令注册成功；浏览器显示、输入和声音仍待用户复测。
- 公网 URL：未部署。

官方资料：
- https://dev.epicgames.com/documentation/en-us/unreal-engine/getting-started-with-pixel-streaming-in-unreal-engine?application_version=5.7
- https://github.com/EpicGamesExt/PixelStreamingInfrastructure/tree/UE5.7
