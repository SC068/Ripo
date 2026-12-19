# C++ / Qt 原生运行

现有 main.py、python -m foldera、launch.py、双击 EXE/VBS 入口均启动同一份 C++/Qt 主程序。Python 启动脚本只负责定位、必要时编译和等待进程；主窗口、预览、数据库、扫描、文件操作、后台任务、撤销、托盘和本地通信在原生进程内运行，不加载 Python 解释器或调用 Python 编解码回调。保留旧 Python 模块用于回归对照，不作为运行失败时的静默回退。

## 构建和启动

需要 Visual Studio 2022 C++ 工具链、CMake 和 Qt 6.10.3 MSVC x64 SDK，包含 Widgets、Svg、Network、Sql、Concurrent、Multimedia、Test 和 imageformats 插件。

    .venv\Scripts\python.exe scripts\build_cpp.py --test
    .venv\Scripts\python.exe launch.py --restart

默认 Qt SDK 位于 C:/Qt/6.10.3/msvc2022_64，可通过 FOLDERA_QT_SDK 指定。未构建或显式重启检测到源码改变时，启动器串行构建并运行原生测试；失败记录在 build/cpp/auto-build.log，不启动未验证的新修订。

开发产物位于 build/cpp/bin/<源码修订>/RelWithDebInfo/。测试通过后才更新 build/cpp/current.json。该目录中的 foldera_cpp.exe 是独立原生应用，直接运行时需将 Qt SDK 的 bin 加入 PATH，并将 QT_PLUGIN_PATH 指向其 plugins。scripts/run_cpp.py 自动设置这些路径。没有生成安装包或发布产物。

正常重复启动复用当前实例，包括托盘中的窗口。只有 --restart 请求旧原生实例安全收尾并释放锁后启动新修订；不终止其他库或项目的进程。旧 Python 实例只允许在显式重启时，根据当前数据目录的锁定 PID 和项目路径识别并替换。

## 实现位置

| 范围 | 原生源码 |
| --- | --- |
| 主窗口、命令、筛选、设置、导航历史 | main_window、window_commands |
| 素材视图、选择、拖放、缩略图队列 | gallery、asset_view、navigation_tree |
| SQL、库、标签、集合、排序、旧结构升级 | catalog、library |
| 重命名、移动、导入、撤销、回收站、导出 | file_operations、library_session |
| 图片、GIF、SVG、PDF、音视频、字体、文本预览 | preview、preview_pane、quick_preview |
| 信息面板、原位编辑、工作区面板、无框窗口 | inspector、workspace_widgets、ui_theme |
| 图片元数据、调色板和额外格式 | media_metadata、image_algorithms、dds_image、avif_image |
| 主进程、托盘、实例锁、用户专用本地管道 | application、bridge、main |

图片缩放、调色板量化和 DDS BC1–BC7 算法使用与原版 Pillow 12.3.0 对应的原生 C 实现；适配层没有 Python ABI。AVIF 使用动态链接的 libvips 原生解码器，scripts/setup_cpp_codecs.py 下载固定版本并验证 npm SHA-512 完整性，依赖保存在忽略提交的 build/cpp/deps/vips。来源为 [sharp-libvips](https://github.com/lovell/sharp-libvips)，[libvips](https://github.com/libvips/libvips) 使用 LGPL-2.1-or-later。Qt 未识别的 PSD/PSB 使用合成图解码。

原素材、数据库结构、64 位时间戳、Windows 文件身份、settings.ini、本地管道名称、浏览器扩展 ID 与协议保持兼容。Chrome 扩展继续使用浏览器要求的 JavaScript。

## 验证

    .venv\Scripts\python.exe scripts\build_cpp.py --test
    .venv\Scripts\python.exe -m pytest tests/test_single_instance.py tests/test_native_parity.py -q

原生 QtTest 验证目录和文件事务回退、分库撤销、后台任务、原位命名、图片元数据、AVIF/DDS 解码、内嵌预览、浏览器接收、文件夹移动排序及撤销、导入选择、轻览和窗口生命周期。日志位于 build/cpp/native-core.log。

启动集成测试使用独立临时数据目录，验证实例复用、显式重启、安全退出和默认入口确实运行 cpp-qt。图像验证仅渲染目标 QWidget，不截取电脑屏幕。性能设计包括有界缩略图缓存、有限解码线程、异步文件任务和扫描让出；没有声称所有机器和素材规模下都不会卡顿。
