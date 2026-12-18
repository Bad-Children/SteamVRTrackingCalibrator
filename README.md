# SteamVR Tracking Calibrator

在 PICO Connect → SteamVR 的驱动输入边界工作的按设备追踪校准工具。它不修改 PICO/SteamVR 原文件，不触碰游戏；SteamVR Home、原生 OpenVR 游戏和 SteamVR OpenXR 都读取同一份调理后的姿态。

**解决躺着或在有限空间玩 VR 的问题。** 通过按设备放大或缩小头显与手柄的追踪位移，让有限的物理移动映射成所需的虚拟空间位移，在不改变真实旋转的前提下扩展可及范围。

![应用图标](src/ui/overlay/assets/svt-256.png)

版本：v0.6，Windows x64。GitHub 仓库只保存 **源码、根目录项目说明和编译脚本**；可直接下载的编译成品作为 GitHub Releases 附件发布，不放在Git分支里。

## 功能

- **HMD / 左手柄 / 右手柄独立**：每设备 X/Y/Z 位移增益（默认1×）、可选固定偏移，以及“此设备应用倍率/偏移”单设备开关。
- **校准零点**：首次有效姿态自动为参考；点“重新校准零点”把当前姿态重新作为零点，清除之前的倍率偏差。
- **倍率不跳坐标**：运行中改任一轴 gain，从该设备上次报告位置连续重锚，当前不移动，未来实际位移才按新倍率计算。固定偏移单独变化是有意的静态平移。
- **同步左右手柄**：勾选后，头显的人为额外位置/线速度偏移（含倍率偏差与固定偏移）等量加到左右手，同时保留手柄各自倍率/偏移；真实物理移动由各自追踪提供，整套身体同移时相对姿态保持。
- **中文 SteamVR Dashboard Overlay**：总开关默认关闭；配置保存即热更新（包装驱动约50ms内采用）。
- **外观**：自绘图标、深海军蓝/青绿/琥珀主题；图标同时嵌入 EXE 与 Dashboard 缩略图。
- **旋转/角速度/加速度与追踪标志**不变；未跟踪/无效姿态不伪造。

## 加减按钮操作

- 增益框可直接键入，也可用 `-`/`+`。
- **新按下当帧立即加一份 `initialStep`**（默认 `0.005`），反馈不等松开；同一次按压中扳机抖动/重复激活会合并，松开不会重复加。
- 松开保持稳定达 `debounceSeconds`（默认0.10s）结束本轮；下一次按下立即响应。
- 按住满 `holdStartDelaySeconds`（默认0.18s）进入加速：每1/60s加 `initialStep × round(exp(growthExponent × 已按住秒数))` 份，单次步长始终是 `initialStep` 的整数倍，所以值只落在干净网格上，不会累积长浮点小数。
- 默认 `growthExponent=0.19198`，约10秒从1到10：刚按1.005、0.5s≈1.10、1s≈1.25、2s≈1.55、5s≈3.39、10s≈10.0。
- 按钮操作把值吸附到 `initialStep` 网格（范围±100）；旧版长浮点值在新版首次启动时自动清理并保存。手动输入可任意值，下次按钮操作再吸附。
- 参数在运行版的 `data\gain_input.json`，保存后 Overlay 自动重载，不用重启或重编译。字段：`initialStep`(0,10]、`growthExponent`[0,10]/s、`holdStartDelaySeconds`[0,2]、`debounceSeconds`[0,2]；无效修改会在日志提示并保留上次有效值。

## 下载发布版

已发布成品：[GitHub Releases v0.6](https://github.com/Hop-Children/SteamVRTrackingCalibrator/releases/tag/v0.6)。下载附件 `SteamVRTrackingCalibrator-v0.6-win64.zip`，解压后是完整运行包。仓库源码树中不再保留 `release\` 目录或重复的编译二进制。

```text
SteamVRTrackingCalibrator\
├─ svt_overlay.exe                   设置界面（图标/版本资源已嵌入）
├─ openvr_api.dll                    真正 Valve OpenVR 客户端库（Overlay用）
├─ pico_proxy_driver\                我们编译的 PICO→SteamVR 包装驱动
│  ├─ driver.vrdrivermanifest
│  └─ bin\win64\driver_pico.dll
├─ install.cmd / install.ps1          本地安装
├─ start.cmd / start.ps1              日常启动
├─ uninstall.cmd / uninstall.ps1      恢复官方流程
├─ register.ps1                       内部注册助手
└─ README.txt                         运行版简短说明
```

发布包**不包含** PICO 的驱动或资源、不包含任何链接，也没有 `data`、`state` 或配置模板。配置由程序第一次运行自动生成。

### 安装

1. 把下载的 ZIP 解压得到 `SteamVRTrackingCalibrator\`，可放到任意本地目录作为**运行版**。本项目本机当前运行版是 `runtime\SteamVRTrackingCalibrator\`；`runtime/`、`build/` 都是本机结果，不进 Git。
2. 确保已装 PICO Connect 和 SteamVR，运行运行版里的 `install.cmd`。
   - 自动识别 PICO：注册表卸载项、运行中的 PICO Connect 路径、常见安装位置。
   - 找不到时弹出文件夹选择框；也可 `install.cmd -Pick` 或 `install.cmd -PicoRoot "D:\Program Files\PICO Connect"`。
   - 只在运行版内建立 `driver_pico_original.dll`：优先是指向本机 PICO 原版 DLL 的符号链接（无权限时自动复制原版 DLL 和必要依赖到运行版本地）；在运行版内建立 `resources` Junction 指向本机 PICO `openvr_driver\resources`（失败时复制）。
   - **PICO Connect / SteamVR 原文件保持只读不改**。
   - 创建运行版 `data\` 并保存 `pico_path.txt`；写入 SteamVR 当前用户 `external_drivers` 指向运行版包装驱动，官方原注册备份在运行版 `state\backups`。
   - 成功后自动调用 `start.ps1`。
3. 以后双击运行版里的 `start.cmd`。它会把 PICO 启动时写回的原版路径改为仅使用本运行版包装驱动，必要时启动 SteamVR，并打开 Overlay。如果刚冷启动 PICO 后暂时没有手柄/姿态，保持 PICO Connect 运行，只关闭 SteamVR 后重跑 `start.cmd`。
4. 恢复官方流程：关闭 PICO Connect 和 SteamVR，运行运行版 `uninstall.cmd` 还原原注册。可选 `uninstall.cmd -RemoveLocalLinks` 移除本地链接/联接。

### 运行配置在哪里

**配置只在运行版的 `data\` 里，项目源码/发布包里没有配置目录。** 首次启动 Overlay 时自动生成：

- `data\active_profile.json`：总开关、零点代次、同步开关、三设备倍率/偏移。
- `data\gain_input.json`：步进参数，可编辑自动重载。
- `data\pico_path.txt`：本机选择的 PICO 路径。
- `data\overlay.log`、`data\pico_proxy_driver.log`：运行日志。
- `state\backups\openvrpaths_backup.json`：安装时原始 SteamVR 驱动注册备份。

程序用自身模块位置解析数据路径，不依赖开发目录绝对路径：Overlay 使用 EXE 同目录 `data\`；包装 DLL 位于 `pico_proxy_driver\bin\win64`，向上三级取运行版根目录的 `data\`。所以复制运行包到任何位置后都读写自己的文件，不会回写 Program Files 或别的目录。

## 源码与结构

```text
src/
├─ ui/overlay/                  Dashboard界面、D3D11、ImGui主题、加减长按控件
│  ├─ assets/                   自绘图标 svt.ico/png、生成脚本、资源说明
│  └─ app.rc                    嵌入应用图标与版本资源
├─ packaging/                   运行版脚本权威源码：install/start/uninstall/register(.ps1/.cmd)、README.txt
├─ config/                      Profile schema/JSON/原子存储、GainInputConfig解析校验
├─ logic/                       纯姿态数学、RuntimeFilter（参考/增益/同步）
└─ drivers/pico_proxy/          包装驱动：HmdDriverFactory、代理宿主与设备、角色识别、姿态过滤
```

- `src/config` 只包含源码默认值，不持有配置文件。将来自动生成到运行版的 `data\active_profile.json` 和 `data\gain_input.json`。
- `src/logic` 不依赖 UI/驱动。核心公式：`reported = anchor + gain*(raw-reference)+offset`；同步时将 HMD 的 `filtered-raw` 位置和速度增量加到左右手。
- `src/drivers/pico_proxy` 由 SteamVR 加载；它通过原版别名加载未修改的 PICO 驱动，代理 `IVRServerDriverHost::TrackedDevicePoseUpdated`，只过滤 HMD/左右手的位置与线速度，其他所有接口/输入/手部追踪/显示原样转发。

## 从源码构建

要求：Windows x64、Visual Studio Build Tools 2022（MSVC C++20）、CMake；第三方依赖版本：OpenVR v2.18.4、Dear ImGui v1.93.1、nlohmann/json v3.12.0、Python+Pillow（仅重建图标用）。本机 `resources\sdk`、`resources\third_party` 是构建依赖缓存，不属于提交内容（`.gitignore` 全部忽略 `/resources/`），重新克隆后按相同版本准备。

根目录的 **`build.cmd`** 是完整编译入口：自动查找本机CMake，检查本地依赖，使用根 CMakeLists 指向 `src` 源码，配置到 `build\native`，编译 Release 到 `build\Release`，并把 `src\packaging` 的安装/启动/卸载脚本和README同步进去。编译后的 `build\Release` 就是完整可直接安装的运行包。可直接双击或在命令行运行：

```powershell
.\build.cmd
```

等价的 CMake 手动命令：

```powershell
cmake -S . -B build/native -G 'Visual Studio 17 2022' -A x64
cmake --build build/native --config Release --parallel 8
```

输出目录 `build/Release` 包含 `svt_overlay.exe`、`openvr_api.dll`、`pico_proxy_driver/bin/win64/driver_pico.dll`、manifest、安装/启动/卸载脚本及 `README.txt`。`build/` 全部可再生、不进Git；发布新版本时把 `build\Release\` 内容作为 `SteamVRTrackingCalibrator\` 目录压成 ZIP，创建 Git tag 并上传到 GitHub Releases。打包脚本源和图标资源都在源码树中。重建图标：

```powershell
python src\ui\overlay\assets\generate_branding.py
```

## 已知边界

- 仅支持 Windows x64，实机验证 PICO Connect 10.6.6 / SteamVR 当前环境；PICO 更新可能改变驱动内部接口。
- 修改的是 PICO 后端提交给 SteamVR 的 HMD/左右手位置、线速度；不修改游戏插件，不注入游戏。
- PICO 原版驱动/资源通过运行版本地符号链接/Junction 引用；删除或移动 PICO/运行版后需重新运行 `install.cmd`。
- GitHub 分支只提交源码、根目录 README 和构建配置；不提交 `build/`、`release/`、`runtime/`、`resources/`、开发文档和本机日志。编译成品只在 GitHub Releases 附件中发布。
