# 开发与测试包一致性

打包不能改变软件的操作、状态、适用范围、数据处理或反馈。部署目录与源码构建入口可以不同，不得借此维护另一套业务逻辑。

## 唯一部署入口

1. 双击 `build.cmd` 或运行 `scripts/package_windows.py`。已验证修订直接复用；源码变化时先运行 `scripts/build_cpp.py --test`。
2. 默认产物为 `dist/Ripo-Setup.exe`，验证用的完整原生载荷保存在 `dist/Ripo/`。
3. 打包直接复制同一个 foldera_cpp.exe（在包内命名 Ripo.exe）、foldera_native.dll、原始 launch.py、main.py、run_cpp.py、浏览器脚本、语言及扩展资源。
4. Python 使用开发机实际解释器、完整标准库，以及 `requirements.txt` 明确声明的运行依赖及其传递依赖。按安装 RECORD 复制完整依赖包的原始文件并逐文件核对，包括 PySide6 Essentials、shiboken6、Pillow；教程制作、测试、打包等开发工具不属于运行依赖。省略可重建的字节码缓存；不进行隐藏导入猜测、库内文件裁剪、冻结模块替换或生成简化启动脚本。相同 site 配置禁止用户级依赖混入。
5. Qt 按 windeployqt 的真实源文件映射部署并逐项校验。VC 运行库与开发原生进程使用的版本一致；ICU 使用操作系统接口，不捎带其他工具的同名 DLL。AVIF 使用同一个已校验的 libvips。

## 强制门禁

verify_package_parity.py 同时检查包内文件与当前开发文件的 SHA-256、必需入口与九套语言是否齐全、声明的完整运行依赖是否遗漏、Python／Qt／Pillow／TLS 等实际加载模块是否一致、解释器搜索路径是否逃回开发机目录。音视频预览需要 Qt Multimedia 和 FFmpeg；不部署未使用的 Qt PDF。包内启动脚本和开发启动脚本分别使用独立空配置运行 --self-check，启动报告必须相同。

package-sources.json 记录构建输入来源，package-files.json 记录成品文件摘要，package-parity.json 记录实际运行模块及启动结果。它们不是测试通过即可免审查的凭证；新增功能仍要补与行为有关的同一套回归。

## 安装与更新

安装器编译前核对测试过的源码修订、打包一致性、空配置启动结果、完整文件清单及文件摘要。安装目录保留 LICENSE、NOTICE 和第三方声明。开发凭据、签名密钥和调试符号不得进入载荷。

安装器使用固定 AppId 和 UsePreviousAppDir 记住安装位置。更新前先请求程序完成后台任务并退出，再检查目标目录的占用。旧文件只在属于安装器记录、已不在新版清单且内容哈希仍匹配时移除。用户修改或新增的文件、APPDATA 和素材库均保留。

构建和验证在临时目录完成，成功后才整体替换输出。运行以下命令可在本机验证首次安装、快捷方式、运行中覆盖更新、旧文件清理、数据保留和卸载。测试会暂时使用当前用户的卸载注册和快捷方式，结束后恢复。

    .venv/Scripts/python.exe scripts/verify_installer.py dist/Ripo-Setup.exe dist/Ripo
