# 源码分类

| 目录 | 职责 | 依赖/备注 |
|---|---|---|
| `logic/` | 纯数学 `applyTransform` 与无UI `RuntimeFilter`；不读写文件除通过注入的配置存储 | 可独立测试；头文件在 `logic/include/svt/logic` |
| `config/` | `Profile` schema、JSON原子存储、默认路径；可编辑 `GainInputConfig` 解析校验/默认写入 | 头文件 `config/include/svt/config`；仅私有依赖 nlohmann-json |
| `ui/overlay/` | Dashboard窗口生命周期、D3D11纹理、ImGui主题/中文界面、长按步进控件状态机、嵌入图标资源 `app.rc` | 不实现数学与驱动；只调用 config + OpenVR Overlay API |
| `drivers/pico_proxy/` | 主线包装驱动：`HmdDriverFactory`、代理 `IVRDriverContext`/host/tracker、角色识别、调用RuntimeFilter | 不修改PICO原文件；不链接游戏 |
| `experimental/openvr_api_proxy/` | 已被否决的逐游戏`openvr_api.dll`代理源码 | 不注册、不部署 |
| `experimental/openxr_layer/` | OpenXR隐式层实验源码+manifest | 不注册，非当前主线 |

依赖方向：`ui → config → logic`；`drivers → logic＋config`；`logic` 不依赖UI或Windows驱动。

配置模板不随项目保存：默认值在源码中，程序首次运行时在可执行文件相对 `data\` 自动生成 `active_profile.json` 与 `gain_input.json`。
