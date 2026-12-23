# 架构说明

EZ4Connect 使用轻量级分层架构。界面层通过 Coordinator 组合应用服务和平台实现，避免
`MainWindow` 直接承担连接进程、配置存储及认证窗口的生命周期。

## 目录职责

```text
core/             连接领域模型与状态机，不依赖界面和平台实现
application/      用例、会话及基础设施端口
infrastructure/   QProcess、QSettings、系统代理、文件和更新检查等实现
presentation/     Qt Widgets 界面、对话框和界面流程 Coordinator
tests/            按端口或纯逻辑边界测试各层行为
```

依赖方向为：

```text
presentation -> application -> core
       |              ^
       v              |
infrastructure -------+
```

`application` 不引用 `presentation` 或具体的 `infrastructure` 类型。具体实现统一由
`MainWindowCoordinator` 创建并注入：

- `CoreProcess` → `ZjuConnectProcess`
- `SystemProxyBackend` → `PlatformSystemProxyBackend`
- `ProfileBackend` → `ProfileManager`

## 主要流程

- `MainWindowCoordinator` 是主界面的组合入口，并维护 VPN 与系统代理之间的生命周期联动。
- `ConnectionUiController` 处理连接、断开、系统代理按钮及错误展示。
- `AuthDialogCoordinator` 管理登录、sudo、验证码、TOTP 和 SSO 对话框。
- `ConnectionSession` 负责核心进程、重连和连接状态，不依赖具体 `QProcess` 实现。
- `ProfileService` 持有当前配置上下文，`SettingsMigrator` 负责配置版本迁移。
- `ProfileMenuController` 同步侧栏、配置菜单和托盘菜单。`TrayController` 从当前连接读取流量与服务器信息，监测 TCP 建连时间。`UpdateCoordinator` 负责手动更新和重启后的状态恢复。
- `NetworkMonitor` 监听网络可用性、传输介质和物理网卡 IPv4 地址变化，通过定时器间隔检测唤醒。网络稳定 2.5 秒后通知会话。自动重试以配置间隔为起点，连续失败时加倍，上限为 60 秒与用户配置间隔中的较大值。连接持续 60 秒后重置计数。
- `SystemProxySession` 串行执行冲突检测、设置和清除。平台后端逐项记录原值与本次写入值，在断开时只还原仍与写入值匹配的项。部分失败保留未完成项供重试。进程结束后快照失效。
- `ProfileSecrets` 通过 `SecretBackend` 读写凭据。macOS 由入口注册钥匙串实现，测试使用内存后端。托管配置以独立标识引用钥匙串记录，读取时匹配服务器和端口。切换配置时，正在连接的会话保留自己的配置上下文。

界面行为放入 `presentation`，用例状态放入 `application`，平台或文件 I/O 放入 `infrastructure`，可独立验证的连接规则放入 `core`。仅在功能横跨多项职责且没有明确归属时新建共享模块，避免重新引入通用的 `utils` 目录。

## 本地验证

在安装 Qt 6.10.3 及对应模块的环境中运行以下命令。Qt 不在默认搜索路径时可用 `CMAKE_PREFIX_PATH` 指定安装目录。

```sh
cmake -S . -B build/release -DBUILD_TESTING=ON -DCMAKE_BUILD_TYPE=Release -DREL_VER=1.3.0
cmake --build build/release --config Release --parallel
ctest --test-dir build/release -C Release --output-on-failure --timeout 60
```

推送到 `master` 或创建 PR 时，GitHub Actions 仅构建 Windows x64 和 macOS ARM64 客户端并运行 CTest。Windows 还会验证部署 Qt 库后的启动和退出。推送 `v*` 标签时复用上述测试，检查核心补丁并仅为这两个目标编译 VPN 核心。测试通过后发布 Windows ZIP 和 macOS DMG，随后生成 macOS 更新清单 `updates/latest.json`。

macOS 工作流在 Intel 执行机上交叉编译 ARM64 客户端，并用 `lipo` 核对架构。推送检查通过 `EZ4CONNECT_HOST_TESTS=ON` 让测试程序在 Intel 上原生运行。该选项默认关闭。在 Apple 芯片的 Mac 上按上面的命令构建即可原生运行 ARM64 测试。

### WebEngine 取舍

v1.3.0 保留 Qt WebEngine 以支持内嵌 SSO。macOS arm64 的本地部署包约 343 MiB，其中 QtWebEngineCore.framework 约 279 MiB。在同一台机器上，使用 Qt 6.10.3 的离屏空窗口对照程序，预热一次后取 7 次运行的中位数。链接基础 Widgets 组件时，峰值常驻内存约 17.5 MiB，运行耗时约 0.02 秒。链接包含 WebEngine 的组件并引用 QWebEngineView 元对象时，对应值约为 29.5 MiB 和 0.04 秒。实验没有创建网页或完成登录，不能据此推算实际 SSO 的资源消耗或完整客户端的启动时间。
