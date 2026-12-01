# 构建、打包与验证

## 1. 取匹配版本的 SDK

增强包的 `PULSE_SDK_PREVIEW` 必须和宿主一致，否则加载时报 ABI 不兼容。本包对应 **Pulse 1.0.62 / sdkPreview 3**。

从 [Pulse Releases](https://github.com/jimmgreen/pulse/releases) 下载对应版本的 `Pulse-NativeSDK-<版本>-windows-x64.zip` 并解压。SDK 是纯源码 + 工具，不含宿主程序。

解压后的关键位置：

```
<SDK>/sdk/native/include/pulse/     公开头文件
<SDK>/tools/extensions/pulse_ext.py 开发 CLI（纯标准库，离线可用）
<SDK>/bin/pulse_plugin_harness.exe  headless 测试宿主
```

体检工具链（`pulse_ext.py` 会自己通过 vswhere 发现 vcvars64 / CMake / Ninja，不需要预先开发终端）：

```powershell
python <SDK>\tools\extensions\pulse_ext.py --pulse <pulse.exe> --json doctor --toolchain
```

## 2. 编译

```powershell
$env:PULSE_SDK_INCLUDE = "<SDK>\sdk\native\include"
python <SDK>\tools\extensions\pulse_ext.py --json build . --config Release
```

或者直接用 CMake：

```powershell
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DPULSE_SDK_INCLUDE="<SDK>\sdk\native\include"
cmake --build build
```

需要源码级调试时用 `-DCMAKE_BUILD_TYPE=RelWithDebInfo`，再把调试器附加到隔离测试宿主的 PID。

产物 `build/local_customcommands.dll` 必须导出 `PulsePluginEntryV1` 和 `PulsePluginSdkPreview`。

## 3. 单元测试

占位符展开和序列化往返有独立测试，不需要宿主：

```powershell
cmake -S . -B build-test -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_STORE_TEST=ON `
      -DPULSE_SDK_INCLUDE="<SDK>\sdk\native\include"
cmake --build build-test
ctest --test-dir build-test --output-on-failure
```

## 4. headless 冒烟测试

不启动 GUI，校验清单、PE64 导出、ABI 生命周期、命令注册和干净卸载：

```powershell
python <SDK>\tools\extensions\pulse_ext.py --json test . --strict-resources
```

加 `--smoke-commands` 会真的触发已注册的命令。本包不预置命令，全新安装时列表为空，所以冒烟测试不会执行任何东西。要验证执行链路，先在设置页加一条指向命令行程序的命令，再用 `--invoke-command <id> --directory <一个安全的空目录>` 触发；指向图形程序（如 TortoiseSVN）会弹窗等你关闭，headless 场景下会超时。

`--strict-resources` 会把「查询了接口但没在 manifest 声明对应 `resources`」报成错误。本包声明的是 `context.read`、`operations.own`、`settings.own`。

## 5. 打包与校验

`native-manifest` 和 `pack` **拒绝覆盖已存在的输出**，重跑前先删掉上一次的产物。

```powershell
python <SDK>\tools\extensions\pulse_ext.py --pulse <pulse.exe> --json native-manifest `
  .\manifest.json --library .\build\local_customcommands.dll --output .\build\manifest.json

python <SDK>\tools\extensions\pulse_ext.py --pulse <pulse.exe> --json pack `
  .\build\manifest.json --output .\build\local.customcommands.pulse-ext

python <SDK>\tools\extensions\pulse_ext.py --pulse <pulse.exe> --json verify `
  .\build\local.customcommands.pulse-ext
```

`verify` 应报 `integrityVerified: true` 和 `hostValidated: true`。未签名时 `signature.signed` 为 false，这是预期的。

## 6. 先在隔离库里验证

**不要拿日常用的 Pulse 当试验场。** 用独立 store + 全新 profile：

```powershell
python <SDK>\tools\extensions\pulse_ext.py --pulse <pulse.exe> --json install `
  .\build\local.customcommands.pulse-ext --store C:\dev\test-store --allow-native --accept-capabilities

python <SDK>\tools\extensions\pulse_ext.py --pulse <pulse.exe> --json enable `
  local.customcommands --store C:\dev\test-store --allow-native

python <SDK>\tools\extensions\pulse_ext.py --pulse <pulse.exe> --json run `
  --store C:\dev\test-store --profile C:\dev\run-1
```

`run` 返回 PID 只证明进程起来了，仍要实际打开插件看行为。profile 必须是新目录，重跑用 `run-2`。

隔离实例里可以核对两处真实产物：

- `<profile>\extension-settings\pkg-<hex>.json` — 插件持久化的命令列表
- `<profile>\extensions\command-cache\pkg-<hex>.json` — 宿主缓存的命令元数据（`flags` 里 64 = 工具栏标记）

改完 DLL 要重装前，先合作式关掉隔离宿主：

```powershell
python <SDK>\tools\extensions\pulse_ext.py --pulse <pulse.exe> --json stop-host `
  --pid <PID> --profile C:\dev\run-1
```

Pulse 默认关窗留托盘，`stop-host` 可能超时。确认命令行里带 `--test-instance` 和你的 store 路径后再结束该进程，**不要误杀日常实例**。

## 7. 装进日常 Pulse

省略 `--store` 即使用默认库 `%LOCALAPPDATA%\Pulse\extensions`：

```powershell
python <SDK>\tools\extensions\pulse_ext.py --pulse <pulse.exe> --json install `
  .\build\local.customcommands.pulse-ext --allow-native --accept-capabilities
python <SDK>\tools\extensions\pulse_ext.py --pulse <pulse.exe> --json enable `
  local.customcommands --allow-native
```

然后重启 Pulse。已加载的 DLL 不会热替换，升级同理。

## 设置页与图标

- 每条命令一行，行内直接提供 **编辑** / **试运行** / **删除** 图标按钮；**新增** 在「命令」标题右侧。已固定到工具栏的命令带「已固定」标记。
- 右键菜单里的命令行副标题显示「程序 + 参数」模板；超过 160 字节会截断。参数带 `{stem}` 时，多选情况下宿主会隐藏这一行副标题。
- 图标选择是 68 个内置 Fluent 矢量图标的网格，每个格子直接显示图形预览；点一下更新当前图标。
- 图标按名字存储（例如 `refresh`、`download`、`folder`）。旧版四条字段的配置读取时默认 `refresh`，升级不会丢命令。
- 「试运行」直接执行该行命令，不经过保存。

## 已知限制

这些都是宿主或 SDK 的硬约束，不是本包的实现选择：

| 项 | 上限 | 来源 |
|---|---|---|
| 每包注册命令数 | 32 | `pulse.commands` |
| 自动钉工具栏 | 每包 2 条 | 宿主 `kPerPackage` |
| 工具栏命令位总数 | 34（分隔符不计） | `ui::kToolbarCommandPins` |
| 工具栏「固定的软件」位 | 8 | `kToolbarAppPins` |
| 单条设置值 | 1024 UTF-8 字节 | `pulse.resources` |
| 设置键名 | 1..64 个 `[A-Za-z0-9._-]` | `pulse.resources` |
| 命令标题 | 128 UTF-8 字节 | `PulseCommandDescriptor` |
| 选择快照 | 4096 项 / 4 MiB | `pulse.context` |
| 并发后台任务 | 每实例 2 | `pulse.tasks` |

本包在此之上自己加的约束：程序路径 ≤ 300 字节、参数 ≤ 560 字节，三个字段都不允许换行（一条命令存成一个设置键，用 `\n` 分隔字段，第五段是图标名）。

其它行为：

- 命令是用户定义的，写不进静态 `contributes.commands`，所以只能动态注册。宿主在每个主窗口打开约 **0.4 秒后**激活本包，命令随后出现。
- 手动移走的工具栏按钮不会再自动加回来；之后清掉工具栏标记也不会取消已固定的按钮。
- Pulse SDK 没有提供插件取消工具栏固定的接口，因此本包不提供「只关工具栏」的开关。右键菜单的显示/隐藏用 Pulse 自带的开关，工具栏用右键菜单命令行的图钉。
- 删除命令不会自动撤掉已固定的工具栏按钮，需要手动移除。
- 取消任务会终止子进程。对 TortoiseSVN 这类图形程序，等于关掉它的进度窗。

## 故障排查

| 现象 | 原因 | 处理 |
|---|---|---|
| `toolchain_not_ready` | MSVC 未初始化 x64 | 跑 `doctor --toolchain` 看 `missingReasons` |
| `PULSE_ERROR_SDK_PREVIEW` | SDK 与宿主预览号不一致 | 换匹配版本的 SDK 重新编译 |
| 命令不出现 | 包仍是禁用状态，或装完没重启 | `enable` 后重启 Pulse |
| 工具栏没按钮 | 每包自动固定已满 2 条，或工具栏已满 | 右键菜单里点图钉手动固定 |
| 图标显示成默认图标 | 旧配置没有图标名，或名字不在 68 个内置图标里 | 编辑命令，在图标网格里重新点选 |
| `missingResourceDeclarations` | 查了接口没声明权限 | 按第 4 节补 `resources` |
| `unloadClean: false` | 线程/句柄没回收 | 停用前注销命令、结束 worker、关句柄 |