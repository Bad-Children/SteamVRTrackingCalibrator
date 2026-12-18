SteamVR Tracking Calibrator v0.6 - Windows x64 运行版
============================================================

这是从项目 release\SteamVRTrackingCalibrator 原样复制的运行版。
发布包里不包含任何 PICO 专有 DLL 或资源，也没有预置链接。

安装（本地）：
  1. 确保 PICO Connect 已安装；建议先退出 SteamVR/PICO Connect。
  2. 双击 install.cmd。
     - 自动从注册表、运行中的 PICO Connect 或常见目录识别 PICO 路径；
     - 识别不到，或者要手动指定/选择，可用命令行：
         install.cmd -Pick
         install.cmd -PicoRoot "D:\你的\PICO Connect"
     - 安装脚本只在当前运行版内建立指向 PICO 原版驱动/DLL 的符号链接或
       本地副本，以及指向 PICO resources 的目录 Junction；
       不会修改 PICO Connect 或 SteamVR 原文件。
     - 初始化 data\active_profile.json、gain_input.json，并把 SteamVR
       当前用户 external_drivers 指向本运行版（原注册备份在 state\backups）。
  3. 安装成功后脚本会自动运行 start.ps1：启动/确认 PICO Connect、SteamVR，
     并在 SteamVR 就绪后打开设置界面。

日常启动：
  双击 start.cmd。PICO 启动时可能写回原版驱动路径，start.ps1 会改写为仅
  使用本运行版包装驱动；如 PICO 刚冷启动没有手柄/姿态，保持 PICO 运行，
  只关闭 SteamVR 后重新运行 start.cmd。

设置界面：
  svt_overlay.exe（start.cmd 会自动打开；也可手动运行）。
  - 单击 +/- 立即改变 0.005（可配置），按住 0.18 秒后指数加速，约 10 秒
    从 1 到 10；步长始终是初始步进的整数倍。
  - 步进配置：data\gain_input.json（保存后自动重载）。
  - 实际倍率/零点：data\active_profile.json。
  - 日志：data\overlay.log、data\pico_proxy_driver.log。

恢复官方流程：
  关闭 PICO Connect 与 SteamVR，然后运行 uninstall.cmd。
  可选 uninstall.cmd -RemoveLocalLinks 移除本运行版的符号链接/Junction。
  本运行版不修改 PICO/SteamVR 原文件，不注入游戏。

限制：
  仅支持 Windows x64，需要已安装 PICO Connect 和 SteamVR。
  原版 PICO DLL 通过符号链接引用（若无权限则安装脚本复制到本地）以及
  resources Junction；若删除/卸载 PICO Connect 或移动本文件夹，重新运行
  install.cmd。仅验证了 PICO Connect 10.6.6。
