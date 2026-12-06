# noctalia-desktop

`noctalia-desktop` 是基于 `pcmanfm-qt`（GPLv2+）裁剪重构的透明 Wayland 桌面图标层，专为 Noctalia 桌面壳层设计。程序移除了文件管理窗口、标签页、卷自动挂载与内置壁纸渲染，仅保留 `XDG_DESKTOP_DIR` 图标显示、拖拽布局、右键菜单与快捷键操作，以全透明 Alpha 表面透传底层 Noctalia 壁纸，并将文件夹打开、壁纸选择与桌面小组件编辑委派给外部默认文件管理器和 Noctalia Shell。

## 依赖项

- CMake `>= 3.20` 与支持 C++20 的编译器
- Qt 6（`Core`、`DBus`、`Gui`、`Widgets`）`>= 6.6`
- `libfm-qt6` `>= 2.0`
- `layer-shell-qt` `>= 6.0`
- 可选：`Qt6GuiPrivate` 与 `wayland-client`（用于通过 `wl_surface::set_input_region` 挖空 Noctalia 桌面小组件输入区域）
- 可选：`KF6WindowSystem`（用于显式关闭合成器背景模糊与对比度提示）
- 可选：GVFS（用于 `trash:///` 回收站监控与网络挂载卷支持）

## 构建与测试

```bash
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
```

安装至系统或本地前缀：

```bash
cmake --install build --prefix /usr/local
```

## 运行与命令行控制

直接执行 `noctalia-desktop` 会为每个 Wayland 输出创建独立的透明 `wlr-layer-shell` 桌面窗口，默认位于 `bottom` 层、命名空间为 `noctalia-desktop`，并以 `exclusive_zone = 0` 自动避让 Noctalia 顶栏与 Dock 的预留区域。图标默认采用 macOS 风格的右上角起始网格排列（`top-right`、`snap-to-grid`）。

| 参数 | 作用 |
| --- | --- |
| `--profile <NAME>` | 指定配置目录名称，默认为 `default` |
| `--layer <bottom\|background>` | 临时覆盖当前会话的 Layer-Shell 层级 |
| `--show` / `--hide` / `--toggle` | 显示、隐藏或切换桌面图标可见性，可配合 `--screen <OUTPUT>` 指定输出 |
| `--clean-up` | 清除自定义图标坐标并按当前排序重新排列 |
| `--clean-up-by <CRITERION>` | 按 `name`、`kind`、`date-modified`、`date-created` 或 `size` 一次性整理网格，可配合 `--screen <OUTPUT>` 指定输出 |
| `--stacks` / `--no-stacks` / `--toggle-stacks` | 启用、关闭或切换 macOS 风格桌面文件叠放（Stacks） |
| `--stack-group-by <MODE>` | 设置叠放分组方式（`kind`、`date-modified`、`date-created`、`tags`） |
| `--set-exclusion-rects <SPEC>` | 按 `x,y,w,h;...` 覆盖运行时避让与穿透矩形，传入空字符串可清除，可配合 `--screen <OUTPUT>` 使用 |
| `--multi-screen-mode <MODE>` | 设置多屏图标归属策略（`independent`、`primary-only`、`mirror`） |
| `--reload` | 重新读取磁盘配置文件并刷新桌面窗口 |
| `--preferences [--page <general\|layout\|advanced>]` | 打开桌面偏好设置窗口（兼容 `--desktop-pref=<PAGE>`） |
| `--desktop-off` | 关闭桌面图标层 |
| `--daemon` | 无窗口时保持进程常驻 |
| `--quit` | 通知正在运行的主实例保存图标位置并退出 |

## 配置、快捷键与主题联动

配置文件位于 `$XDG_CONFIG_HOME/noctalia-desktop/<profile>/settings.conf`，各输出图标坐标保存于同目录的 `desktop-items-<output>.conf`，独立多屏归属映射保存于 `screen-assignments.conf`。程序注册独立会话总线服务 `org.noctalia.Desktop`（对象路径 `/Desktop`），不占用 `org.pcmanfm.PCManFM` 或 `org.freedesktop.FileManager1`，可与系统已安装的 `pcmanfm-qt` 并行共存。

默认桌面交互对齐 macOS Finder 习惯：按 `Return` / `Enter` 或延迟单击已选中项的文件名标签触发内联重命名（自动选中不含扩展名的文件名主干），按 `Ctrl+O` 或双击打开项目，按 `Ctrl+I` / `Alt+Return` 查看属性，按 `Space` 切换快速预览（优先调用 `QuickLookCommand`、其次自动探测 `sushi` / `gloobus-preview`，缺失时使用内置轻量图片/文本/元数据预览窗）。桌面文件名默认启用 `Medium` 字重与 `[Desktop] LabelBackdrop=scrim` 自适应半透明对比度胶囊（另支持跟随 Noctalia 暗亮模式的 `theme-pill` 磨砂胶囊与无边框 360° 柔和模糊光晕 `halo`，其中 `halo` 支持按 `LabelHaloRadius` `1–10 px`、`LabelHaloStrength` `0–200 %` 及 `ShadowColor` 颜色与透明度调节），并为小尺寸图标保留足够标签宽度，保证在纯白、纯黑与高反差壁纸下清晰可读。上述行为与 `!` 未信任角标显示均可在偏好设置中调整。

当 `FollowNoctaliaTheme=true` 时，程序会通过 Noctalia IPC（`theme-mode-get`）与 `~/.local/state/noctalia/settings.toml` 监听暗亮模式，并自动监视以下配色文件以热更新选中胶囊高亮色与框选色（兼容 `noctalia theme --both` / 单模式 JSON 与 `pywal` 格式）：

```bash
noctalia theme /path/to/wallpaper.png --both -o ~/.config/noctalia-desktop/colors.json
```

未提供 JSON 文件时，按自定义 `AccentColor` 与当前 Qt 系统调色板顺序回退。桌面右键菜单在检测到 `$XDG_RUNTIME_DIR/noctalia-$WAYLAND_DISPLAY.sock` 或 `noctalia` 命令时，会直接提供壁纸选择（`panel-open wallpaper`）与桌面小组件编辑（`desktop-widgets-edit`）入口。

## 排列模式、一次性整理与桌面叠放

`[Layout]` 分节支持 `snap-to-grid`、`keep-sorted` 与 `free` 三种排列模式。在 `free` 模式下拖动单个或多个图标时，程序记录指针抓取偏移并保留其余未移动图标的当前视觉坐标，同时将后拖动或新拖入的图标抬升至叠放顶层（相对层序以 `z` 键随坐标保存于 `desktop-items-<output>.conf`）。当多个图标部分重合时，绘制与命中按自底向上/自顶向下的层序计算，优先匹配图标非透明像素外接框与逐行文件名胶囊，保留下方图标露出区域的可见性与可点击性；选中的图标会临时置于所有未选中图标之上，取消选中后立即恢复原有层序。在 `free` 与 `keep-sorted` 之间切换时会保留磁盘上的自定义像素坐标。在 `snap-to-grid` 与 `free` 模式下，右键菜单的 `Clean Up By`、命令行 `--clean-up-by` 与 DBus 方法 `cleanUpBy(screenName, criterion)` 可按名称、类型、修改日期、创建日期或大小一次性将图标排入避让小组件后的网格槽位，同时保留后续自由拖动能力。

启用 `UseStacks=true`（通过桌面右键菜单 `Use Stacks`、偏好设置 `Layout & Wayland` 页、CLI `--stacks` 或 DBus `setStacksEnabled` / `toggleStacks` / `setStackGroupBy`）后，`DesktopStackProxyModel` 会在 `Fm::ProxyFolderModel` 之上按 `StackGroupBy`（`kind`、`date-modified`、`date-created`、`tags`，其中 `tags` 读取 Linux `user.xdg.tags` 扩展属性）将数量不少于 2 的常规文件折叠为扇形叠放卡片并显示数量角标与最多 3 张预览缩略图；文件夹、挂载卷、系统快捷方式与单文件分类保持独立显示。单击或按 `Return` 可在原地展开叠放（并在组首保留可点击的折叠头卡片与柔和分组背板），点击折叠头、右键成员选择收起或按 `Esc` 即可重新折叠。关闭 `UseStacks` 后，桌面图标恢复原先保存的自定义坐标。

## 桌面小组件避让与输入穿透

Noctalia 桌面小组件同样运行在 `bottom` 层，命名空间为 `noctalia-desktop-widget-*`。程序在启用 `AvoidNoctaliaWidgets` 或 `PassthroughWidgetInput` 时，会监视 `$XDG_CONFIG_HOME/noctalia/config.toml` 与 `$XDG_STATE_HOME/noctalia/settings.toml` 中的 `[desktop_widgets]` 与 `[accessibility] ui_scale` 配置，合并 `widget_order` 中的活动小组件并按输出分辨率比例重映射、旋转外接矩形与 `0.5` 最小可见比例钳制规则计算区域。

图标布局引擎使用附加 `WidgetAvoidancePadding`（默认 `8 px`）后的矩形自动避让小组件。启用 `PassthroughWidgetInput` 且编译期检测到 `Qt6GuiPrivate` 与 `wayland-client` 时，程序通过 `wl_compositor_create_region` 与 `wl_region_subtract` 从 `wl_surface` 输入区域减去精确的小组件边界，在不裁剪绘制的前提下将指针事件直接透传给下层交互式小组件；外部脚本也可通过 DBus 方法 `org.noctalia.Desktop.setExclusionRects(screenName, rectsSpec)` 或命令行 `--set-exclusion-rects` 动态更新排除区域。当 `RespectExclusiveZones=true` 且顶栏或左侧栏占用了预留区域时，小组件坐标以表面局部坐标系计算；若合成器将晚启动的 `noctalia-desktop` 置于小组件之上，仍建议在合成器规则中将 `noctalia-desktop` 固定在小组件之下，或在 `[Wayland]` 中调整 `Layer`。

## 只读挂载卷图标

程序通过 GIO `GVolumeMonitor` 监听 `mount-added`、`mount-changed` 与 `mount-removed` 信号，仅镜像已经挂载的卷，不自动挂载设备，也不弹出自动运行对话框。配置项位于 `[Volumes]` 分节，默认显示外置磁盘（`ShowExternalDisks=true`）、可移动介质（`ShowRemovableMedia=true`）与已连接服务器（`ShowConnectedServers=true`），默认隐藏非系统内置分区（`ShowHardDisks=false`），并自动过滤根分区、系统目录与 `trash`/`computer`/`network` 等虚拟协议。

每个可见挂载卷会以确定性文件名 `noctalia-vol-<sha1_12>.desktop` 写入 `XDG_DESKTOP_DIR`（带有 `X-Noctalia-Desktop-Volume` 标记键且仅在内容变化时原子更新）。启用 `VolumesFirst=true` 时，挂载卷图标会优先排列在常规文件与文件夹之前。右键挂载卷提供打开、在终端中打开、快速预览、固定位置、异步推出或卸载与查看挂载点属性；将文件拖放到挂载卷图标上默认复制文件（按住 `Shift` 改为移动），将可卸载卷拖放到回收站图标上会触发推出或卸载。程序在卸载卷或正常退出前保留挂载卷的自定义坐标，退出时仅清理带有自身标记键的托管文件，保留用户自建的 `.desktop` 文件。

## 多屏策略与高级文件体验

`[Desktop]` 分节的 `MultiScreenMode` 支持三种多屏图标归属策略，默认为 `independent`（各文件归属于单个输出并持久化至 `screen-assignments.conf`；未分配文件及已断开输出上的文件会临时显示在主屏上，同时保留原有归属记录，待该输出重新连接后自动恢复），另支持 `primary-only`（仅主屏显示图标，副屏保持透明透传表面与右键菜单）与 `mirror`（所有已连接输出镜像显示全部文件）。开启多屏且处于 `independent` 模式时，可将图标直接跨 `DesktopWindow` 拖拽到另一台显示器以迁移归属与落点（`free` 模式会保留多选图标的相对偏移并抬升叠放层序），也可在右键菜单的 `Move to Display` 子菜单中指定目标输出，或通过命令行 `--multi-screen-mode` 与 DBus 方法 `setMultiScreenMode(mode)`、`moveItemsToScreen(fileNames, screenName)` 动态控制；在开启桌面叠放时，各屏幕仅对归属于本屏的可见文件分组。

选中一个或多个常规本地文件或文件夹后，按 `Ctrl+Shift+N` 或右键选择 `New Folder with Selection` 会在 `XDG_DESKTOP_DIR` 中创建不重名目录（保留主选中项的网格或自由位置及当前屏幕归属），调用 `Fm::FileOperation::moveFiles` 移入所选项目，并在新目录完成布局后自动选中并进入内联重命名。拖动文件悬停在桌面文件夹或已挂载卷图标上达到 `[Behavior] SpringLoadedDelayMs`（默认 `800 ms`，范围 `250–2500 ms`，由 `SpringLoadedFolders=true` 控制）时，目标图标会在触发前显示脉冲高亮环，并通过外部默认文件管理器打开该目录或卷；单次悬停仅触发一次，移离目标、放下文件、隐藏窗口或退出时立即取消计时器。

文件颜色标签遵循 Linux `user.xdg.tags` 扩展属性标准，与桌面叠放的 `StackGroupBy=tags` 及 KDE Dolphin / Baloo 互通。预设提供 7 种 macOS Finder 颜色（`Red`、`Orange`、`Yellow`、`Green`、`Blue`、`Purple`、`Gray`，读取时兼容中文颜色名与 `grey` 别名），并以逗号分隔的英文规范名与用户自定义标签共存。右键菜单 `Tags` 子菜单支持勾选或取消预设颜色、`Edit Custom Tags...` 编辑全部标签及 `Clear Color Tags` 仅清除颜色标签；当 `[Desktop] ShowTagDots=true` 时，图标文件名首行左侧会内联绘制最多 3 个带描边的叠放彩色圆点，并随标签修改立即刷新缓存与 `Tags` 叠放分组。若目标文件系统不支持扩展属性，程序会弹出提示说明原因。

## 许可证

遵循 GNU General Public License v2.0 或更高版本，详见 [LICENSE](LICENSE)。
