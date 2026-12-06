# noctalia-desktop

`noctalia-desktop` 是基于 `pcmanfm-qt`（GPLv2+）裁剪重构的透明 Wayland 桌面图标层，专为 Noctalia 桌面壳层设计。程序移除了文件管理窗口、标签页、卷自动挂载与内置壁纸渲染，仅保留 `XDG_DESKTOP_DIR` 图标显示、拖拽布局、右键菜单与快捷键操作，以全透明 Alpha 表面透传底层 Noctalia 壁纸，并将文件夹打开、壁纸选择与桌面小组件编辑委派给外部默认文件管理器和 Noctalia Shell。

## 依赖项

- CMake `>= 3.20` 与支持 C++20 的编译器
- Qt 6（`Core`、`DBus`、`Widgets`）`>= 6.6`
- `libfm-qt6` `>= 2.0`
- `layer-shell-qt` `>= 6.0`
- 可选：GVFS（用于 `trash:///` 回收站监控与虚拟文件系统支持）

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
| `--reload` | 重新读取磁盘配置文件并刷新桌面窗口 |
| `--preferences [--page <general\|layout\|advanced>]` | 打开桌面偏好设置窗口（兼容 `--desktop-pref=<PAGE>`） |
| `--desktop-off` | 关闭桌面图标层 |
| `--daemon` | 无窗口时保持进程常驻 |
| `--quit` | 通知正在运行的主实例保存图标位置并退出 |

## 配置、快捷键与主题联动

配置文件位于 `$XDG_CONFIG_HOME/noctalia-desktop/<profile>/settings.conf`，各输出图标坐标保存于同目录的 `desktop-items-<output>.conf`。程序注册独立会话总线服务 `org.noctalia.Desktop`（对象路径 `/Desktop`），不占用 `org.pcmanfm.PCManFM` 或 `org.freedesktop.FileManager1`，可与系统已安装的 `pcmanfm-qt` 并行共存。

默认桌面交互对齐 macOS Finder 习惯：按 `Return` / `Enter` 或延迟单击已选中项的文件名标签触发内联重命名（自动选中不含扩展名的文件名主干），按 `Ctrl+O` 或双击打开项目，按 `Ctrl+I` / `Alt+Return` 查看属性，按 `Space` 切换快速预览（优先调用 `QuickLookCommand`、其次自动探测 `sushi` / `gloobus-preview`，缺失时使用内置轻量图片/文本/元数据预览窗）。上述行为与 `!` 未信任角标显示均可在偏好设置中调整。

当 `FollowNoctaliaTheme=true` 时，程序会通过 Noctalia IPC（`theme-mode-get`）与 `~/.local/state/noctalia/settings.toml` 监听暗亮模式，并自动监视以下配色文件以热更新选中胶囊高亮色与框选色（兼容 `noctalia theme --both` / 单模式 JSON 与 `pywal` 格式）：

```bash
noctalia theme /path/to/wallpaper.png --both -o ~/.config/noctalia-desktop/colors.json
```

未提供 JSON 文件时，按自定义 `AccentColor` 与当前 Qt 系统调色板顺序回退。Noctalia 桌面小组件同样运行在 `bottom` 层（命名空间为 `noctalia-desktop-widget-*`）。若合成器将晚启动的 `noctalia-desktop` 置于小组件之上，可在合成器规则中将命名空间 `noctalia-desktop` 固定在小组件之下，或在配置 `[Wayland]` 中调整 `Layer`。桌面右键菜单在检测到 `$XDG_RUNTIME_DIR/noctalia-$WAYLAND_DISPLAY.sock` 或 `noctalia` 命令时，会直接提供壁纸选择（`panel-open wallpaper`）与桌面小组件编辑（`desktop-widgets-edit`）入口。

## 许可证

遵循 GNU General Public License v2.0 或更高版本，详见 [LICENSE](LICENSE)。
