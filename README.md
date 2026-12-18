# AkOCR

<img src="assets/doc_media/iris-icon.png" width="96" height="96" alt="AkOCR 的像素鸢尾花图标">

由 Akatini 开发，项目仍在开发中。

**Windows 截图、贴图、文字识别与图片翻译。** 从托盘或全局快捷键启动，在任意显示器框选。截到的区域可以直接标注、贴在桌面上，或用来识别和翻译。已有图片可以打开或粘贴到图片工作台。

![产品总览。多屏截图可以直接标注和贴图，截图与工作台都能识别文字、输出译文和生成译图](assets/doc_media/overview.svg)

## 截屏和贴图

按 `Ctrl+Alt+A` 进入截图，移到目标屏幕再拖选。选区可整体移动，也可以拖动边和角调整大小。可以直接在选区内画线、画框、画箭头或擦除标记，完成后再复制、保存或贴图。悬浮贴图支持滚轮缩放、右键标注和双击关闭。

![正在截图选区内标注英文指南。第二行被红框和箭头标出，选区下方显示标注工具栏](assets/doc_media/capture-annotation.png)

## 识别和翻译

截图工具栏提供 **识别、翻译、译图**。识别结果里可以划选一段文字，在右侧查看译文。**翻译**输出文字，**译图**尽量按原文的位置、字号和角度把译文贴回图中。

图片工作台左边是参考图，右边显示识别、译文、译图或标注结果。原图和译图可同步缩放、查看同一位置。满意的结果可以暂存到左侧，支持 `Ctrl+Z` 撤销和 `Ctrl+Y` 重做，保存时以左侧参考图为准。工作台和结果窗口可用标题栏图钉置顶。

![图片工作台的实际翻译结果。左侧是英文截图指南，右侧是回贴到对应位置的中文译图](assets/doc_media/image-workbench.png)

## 构建与配置

在 Windows 上使用 CMake 3.15+、C++17 编译器和与之匹配的 Qt 6.5+（Widgets、Network）。如果 CMake 找不到 Qt，可通过 `CMAKE_PREFIX_PATH` 指向 Qt SDK。

```powershell
cmake -B build
cmake --build build
```

运行 `bin/AkOCR.exe`，从托盘图标打开设置。多配置构建的可执行文件位于 `bin/` 下对应的配置子目录。

| 设置 | 可选方式 |
| --- | --- |
| **文字识别** | 本地 PP-OCRv5（ONNX 检测模型、识别模型和字典）、腾讯云 OCR，或 OpenAI / Anthropic 兼容的视觉模型。视觉模型可以搭配本地检测，用于获取文字位置。 |
| **翻译** | 本地 GGUF 翻译模型由应用内置的 `llama-server` 加载。大模型翻译支持 OpenAI 和 Anthropic 兼容协议，两种默认模板均使用 DeepSeek 的 `deepseek-flash`。 |

本地模型需自行准备。远程服务的接口和密钥可在设置中分别编辑，识别和翻译各用自己的配置。程序旁的 `config/` 存放默认模板及本机配置。 [识别接口模板](config/ocr.providers.yaml) · [翻译接口模板](config/translation.providers.yaml)

## C++ 接口

`OcrEngine` 负责识别并返回文字及可用的坐标、置信度。结合 `TranslationEngine` 和 `OcrApplication`，可以在自己的程序中调用整图识别、文字描框与替换、译文输出和译图。源码在 `src/`，运行示例和耗时测试在 `example/`。 [对外接口说明](document/api/对外接口.md)
