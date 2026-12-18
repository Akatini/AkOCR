# ak_ocr

ak_ocr 是一款 Windows 托盘工具。可以截取任意显示器上的区域，直接标注、贴图、识别文字，或者把译文贴回图片。已有图片可以在图片工作台里打开或粘贴。

## 界面演示

**图片工作台**支持原图和译图同步缩放、查看同一处细节。处理结果可暂存为左侧参考图，使用 `Ctrl+Z` 和 `Ctrl+Y` 撤销或重做，确认后再保存。

![图片工作台并排显示原图和译图](assets/doc_media/image-workbench.png)

**截图标注**直接在选区内使用画笔、矩形、箭头和橡皮擦。标注完成后可复制、保存或贴到桌面。

![截图选区中的矩形、箭头和标注工具条](assets/doc_media/capture-annotation.png)

## 使用

- 默认用 `Ctrl+Alt+A` 启动截图，也可从托盘菜单启动。在任意一块屏幕上框选后，可以拖动选区或拉动边和角调整大小。
- 截图工具栏可输出识别结果、译文或译图。识别结果支持划选一段文字自动翻译，可在设置中关闭。工作台、设置和结果窗口可用标题栏图钉切换置顶。
- 贴图可用滚轮缩放，右键直接标注，双击关闭。淡蓝色光边可在设置中关闭。

## 构建与配置

需要 Windows、CMake 3.15+、支持 C++17 的编译器，以及与编译器匹配的 Qt 6.5+（Widgets、Network）。如果 CMake 找不到 Qt，可以给 `CMAKE_PREFIX_PATH` 指定 Qt SDK 路径。

```powershell
cmake -B build
cmake --build build
```

构建后从 `bin/` 启动 `ak_ocr_desktop.exe`，再通过托盘图标打开设置。Visual Studio 等多配置构建器会把程序放在 `bin/` 下相应的配置子目录中。

| 设置 | 可选方式 |
| --- | --- |
| **文字识别** | 本地使用 PP-OCRv5 ONNX 检测模型、识别模型和字典，可选自动、CPU 或 GPU（DirectML）。也可选腾讯云 OCR，或使用 OpenAI / Anthropic 兼容的视觉模型。视觉模型可搭配本地检测定位文字。 |
| **翻译** | 本地选择 GGUF 翻译模型，由应用启动随附的 `llama-server`。大模型翻译支持 OpenAI 和 Anthropic 两种兼容协议，默认模板都使用 DeepSeek 的 `deepseek-flash`。 |

本地模型文件需要自行准备。远程服务的接口 YAML 和密钥可在设置中分别编辑，识别与翻译各自填写。构建时会把默认模板复制到程序旁的 `config/`。[识别接口模板](config/ocr.providers.yaml) · [翻译接口模板](config/translation.providers.yaml)

## C++ 接口与目录

`OcrEngine` 统一输出整页文字和可用的位置、置信度，`TranslationEngine` 提供本地和大模型翻译，`OcrApplication` 提供图片识别、描框、文字替换、译文输出和译图。[功能流程图](assets/doc_media/overview.svg) · [对外接口说明](document/api/对外接口.md)

| 目录 | 内容 |
| --- | --- |
| `src/` | OCR、翻译、图片处理与 Qt 桌面应用 |
| `example/` | 调用示例、桌面测试与推理耗时测试 |
| `config/` | 默认配置与公开接口模板 |
| `document/` | 设计与接口说明 |
| `assets/doc_media/` | 界面演示与流程图 |
