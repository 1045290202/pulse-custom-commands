# 自定义命令 · Pulse 增强包

在 [Pulse](https://github.com/jimmgreen/pulse) 工具栏上放你自己的快捷命令。命令在「设置 → 扩展 → 自定义命令」里增删改，不用重新编译。

装好后是**空的**——不预置任何命令，全部由你自己定义。比如加一条「SVN 更新当前目录」，点一下就拉起 TortoiseSVN 更新你正在浏览的文件夹。

- 每条命令 = 标题 + 程序 + 参数模板，参数里用 `{dir}` 等占位符引用当前位置
- 命令同时出现在右键菜单（归到「自定义命令」子菜单，副标题显示程序与参数）和工具栏
- 执行走 Pulse 的后台任务，有进度胶囊、可取消、成功/失败提示
- 界面文字跟随 Pulse 语言（简中 / 繁中 / 英文）

## 环境要求

| 项 | 值 |
|---|---|
| Pulse | 1.0.62（`sdkPreview = 3`） |
| 平台 | Windows x64 |
| 编译 | MSVC x64 / C++20 / CMake ≥ 3.25 / Ninja |

Pulse 的增强包是与主程序**同进程**的原生 DLL，没有沙箱。只安装你审阅过来源的包。

## 安装

从 [Releases](../../releases) 下载 `local.customcommands.pulse-ext`，然后：

```powershell
$pulse = "C:\Program Files\Pulse\AppRuntime\<hash>\pulse.exe"   # 换成你的实际路径
$ext   = "C:\path\to\pulse_ext.py"                              # SDK 里的 tools/extensions/pulse_ext.py

python $ext --pulse $pulse --json install .\local.customcommands.pulse-ext --allow-native --accept-capabilities
python $ext --pulse $pulse --json enable local.customcommands --allow-native
```

装完默认是禁用状态，`enable` 之后**重启 Pulse** 才会加载。发布包未签名，所以必须带 `--allow-native` 显式同意执行原生代码。

不想用命令行，也可以把包放进 `%LOCALAPPDATA%\Pulse\extensions` 后在 Pulse 的扩展面板里启用。

## 用法

打开「设置 → 扩展 → 自定义命令」：

1. 每条命令一行，行内直接有 **编辑** / **试运行** / **删除** 按钮；**新增** 在「命令」标题右侧
2. 在弹窗里填 **标题** / **程序** / **参数**
3. 从图标网格里点选图标——每个图标都直接显示图形预览
4. 想让它在工具栏上就打开 **固定到工具栏**
5. **保存**

占位符：

| 占位符 | 展开为 |
|---|---|
| `{dir}` | 当前浏览的文件夹 |
| `{path}` | 第一个选中项的完整路径；没有选中项时等于 `{dir}` |
| `{name}` | 第一个选中项的文件名 |
| `{stem}` | 文件名去掉最后一段扩展名 |

几条现成的例子：

```
SVN 更新    C:\Program Files\TortoiseSVN\bin\TortoiseProc.exe
            /command:update /path:"{dir}" /closeonend:1

SVN 提交    C:\Program Files\TortoiseSVN\bin\TortoiseProc.exe
            /command:commit /path:"{dir}"

在此开终端  wt.exe
            -d "{dir}"

复制路径    cmd.exe
            /c echo {path}| clip
```

**工具栏固定**：带标记的命令每个包最多 2 条会自动钉上去；其余的在右键菜单里点那一行的图钉图标手动固定。工具栏一共 34 个命令位。手动移走的按钮不会再自动加回来。

Pulse 的 SDK 目前没有给插件提供「取消工具栏固定」的接口，所以本插件不在设置页里放一个假的工具栏开关。右键菜单的显示/隐藏由 Pulse 自带，工具栏的显示/隐藏用同一行上的图钉。

## 自己编译

```powershell
$env:PULSE_SDK_INCLUDE = "C:\PulseSdk\sdk\native\include"
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

打包、安装、单元测试和已知限制见 [docs/usage.md](docs/usage.md)。

## 许可证

MIT，见 [LICENSE](LICENSE)。Pulse 本身及其 SDK 遵循各自的许可证。