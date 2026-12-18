# ak_ocr

面向 Windows 的 OCR 与图片处理工具，提供桌面截图操作和可复用的 C++ 接口。

## 界面演示

**图片工作台**并排显示原图和译图，可对照检查后将结果暂存到左侧。

![图片工作台的原图与中文译图对照](assets/doc_media/image-workbench.png)

**截图标注**可直接在选区里画框和箭头，完成后可复制或贴图。

![截图选区中的矩形、箭头和标注工具条](assets/doc_media/capture-annotation.png)

## 功能

- **截图与标注**：全局快捷键截图、调整选区、画笔/矩形/箭头/橡皮擦、贴图。默认快捷键为 `Ctrl+Alt+A`，可在设置中修改。
- **OCR**：本地 ONNX 模型、腾讯云 OCR、多模态视觉模型；按统一结果结构返回文字和可用的位置、置信度信息。
- **翻译**：使用 GGUF 模型进行本地翻译，结合页面中相邻文字提供上下文。
- **图片处理**：识别结果描框，替换指定文字或全部匹配文字，将译文按原位置回贴到图片。
- **图片工作台**：粘贴或打开图片，对照原图和处理结果，并暂存、撤销或保存修改。

## 构建

需要 Windows、CMake 3.15 以上版本和 C++17 编译器。桌面应用还需要 Qt 6.5 或以上版本的 Widgets 和 Network 组件。

```powershell
cmake -B build
cmake --build build
```

桌面应用在 Windows 且找到 Qt 时构建到 `bin/ak_ocr_desktop.exe`，运行此文件即可打开托盘应用。如果构建时没有找到 Qt，CMake 会跳过桌面应用。模型文件不包含在仓库中，需要在设置里选择对应的本地文件。

## 模型与配置（还在完善）

- **OCR 模型**：本地识别需要 PP-OCRv5 检测模型、识别模型和识别字典，可从 [ONNX 模型仓库](https://huggingface.co/bluecopa/paddleocr-v5-onnx) 获取，再在「设置 → 文字识别」中选择文件。
- **本地翻译模型**：选择 [GGUF 翻译模型](https://huggingface.co/tencent/Hy-MT3-1.8B-GGUF)。服务程序留空时，软件会尝试使用随应用提供的 `llama-server.exe`；也可在设置中指定该程序。
- **服务配置**：构建后默认配置复制到可执行文件旁的 `config/`。`ocr.yaml` 保存密钥等用户配置，`ocr.providers.yaml` 保存公开的服务参数。开发密钥可放在 `ocr.dev.yaml` 中，该文件优先于 `ocr.yaml` 且不会提交。

首次配置时，在桌面应用的设置页选择 OCR 来源、模型文件和翻译服务。云服务需要在配置文件中填写对应密钥。

## C++ 接口

`OcrEngine` 提供本地、腾讯云和多模态识别入口。`OcrApplication` 在识别基础上提供整页翻译、描框和文字替换。[功能流程图](assets/doc_media/overview.svg) · [对外接口说明](document/api/对外接口.md)

## 项目结构

- `src/`：OCR、翻译、图片处理和桌面应用源码。
- `example/`：识别、翻译、图片处理及耗时示例。
- `config/`：默认 YAML 配置。
- `document/`：设计说明与接口文档。
- `assets/doc_media/`：README 和文档使用的图片及功能图。

模型、测试图片及运行输出按本地资源管理，不随仓库提交。
