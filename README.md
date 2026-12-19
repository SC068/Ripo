# Ripo

面向设计师、插画师和创作者的 Windows 本地素材管理工具。

**[下载 Ripo 最新版 · Windows x64](https://github.com/SC068/Ripo/releases/latest/download/Ripo-Setup.exe)**　·　[更新记录与历史版本](https://github.com/SC068/Ripo/releases)

下载后双击 `Ripo-Setup.exe`，按提示完成安装即可使用，无需单独安装 Python 或 Qt。

从网页收下参考图，按项目整理，再用颜色、标签和尺寸找回它们。灵感积累得越多，越需要一个能找到「上周看到的那张蓝色海报」的地方。

## 从第一张参考图开始

1. **新建素材库**：选择一个空目录，把文件或文件夹拖进窗口。导入会复制素材，外部原件留在原处。
2. **收集网页素材**：通过浏览器扩展拖图或右键收藏，保留来源链接。参见[浏览器采集说明](chrome-extension/使用说明.md)。
3. **建立分类**：按品牌、客户或项目建文件夹。给图片加标签、评分和备注，也可以把常用筛选保存为智能集合。
4. **按画面找图**：按颜色、尺寸、类型等条件缩小范围，按空格预览，用方向键翻阅。查看调色板、取色或拷贝素材，回到设计工具继续工作。

新建的库在 `images/` 保存素材副本，`metadata/` 保存标注，`library.json` 记录库和分类。改名、调整分类无需移动原件。备份时请复制完整素材库目录。详见[素材库结构与回收站](design/OWNED_LIBRARY.md)。

## 常用操作

| 快捷键 | 操作 |
| --- | --- |
| Ctrl+O | 打开素材库 |
| Ctrl+F | 搜索当前库 |
| Space / Esc | 预览 / 退出预览 |
| ← / → | 上一项 / 下一项 |
| Ctrl+滚轮 | 调整缩略图大小 |
| F / 0–5 | 收藏 / 评分 |
| F2 | 原位重命名 |
| Ctrl+Z / Ctrl+Y | 撤销 / 重做 |
| Ctrl+V | 添加剪贴板中的图片、文件或图片链接 |

## 从源码运行

开发环境：Windows x64、Python 3.10、Visual Studio 2022 的 C++ 桌面开发工具、CMake 3.24+、Qt 6.10.3 MSVC 2022 x64（含 SVG、Multimedia、SQL、Test 和图像格式插件）。Qt 默认安装在 C:\Qt\6.10.3\msvc2022_64，其他路径请设置环境变量 FOLDERA_QT_SDK。

在开发命令提示符中执行：

    git clone https://github.com/SC068/Ripo.git
    cd Ripo
    setup.cmd
    .venv\Scripts\python.exe launch.py --restart

首次运行会下载并校验原生解码依赖，编译并运行测试，成功后在项目根目录生成开发启动器 Ripo.exe。日常启动可双击该文件。源码有变化时再次运行上面的最后一条命令。

- [原生程序与测试](cpp/README.md) · [多语言资源](design/I18N.md) · [扩展开发](chrome-extension/开发更新流程.md)
- 运行 build.cmd 生成 Windows 安装包 dist/Ripo-Setup.exe。初次打包会下载 Inno Setup，构建期间将检查扩展签名、依赖与启动结果。详见[打包一致性](design/PACKAGING_PARITY.md)。
- 安装程序会记住安装位置，更新时先让运行中的程序退出，保留用户配置和素材库。

## 许可与署名

Ripo 原创代码由 [SC068](https://github.com/SC068) 和项目贡献者以 [MIT 许可证](LICENSE) 发布。欢迎使用、修改和再分发。分发本软件或其重要部分时，请保留完整的版权声明及许可声明，其中已包含上游仓库链接。

欢迎在衍生项目的 README 或「关于」中标明来源：

> 基于 [SC068 的 Ripo 开源项目](https://github.com/SC068/Ripo)。

[NOTICE](NOTICE) 提供了可复制的署名。第三方组件沿用各自的许可，参见 [第三方源码](cpp/third_party) 和安装目录中的 licenses 文件夹。
