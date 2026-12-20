# AkOCR

<img src="assets/doc_media/iris-icon.png" width="72" height="72" alt="AkOCR 图标">

AkOCR 是一款用 C++ 和 Qt 开发的 Windows 截图工具。截图后可以直接编辑、贴图、识别文字，也可以把译文放回图中。已有图片可在图片工作台打开或粘贴。识别和翻译可以分别选择本地模型或网络服务。项目还在开发中。

[演示视频](#演示视频) · [模型下载与配置](#模型下载与配置) · [构建与运行](#构建与运行)

![亮色图片工作台，左侧为英文参考图，右侧为可暂存的中文译图](assets/doc_media/image-workbench.png)

## 演示视频

录屏演示了截图取色、原位编辑、译图和图片工作台的操作。

![AkOCR 截图和图片工作台演示片段](assets/doc_media/akocr-demo-preview.gif)

[下载完整演示视频（MP4，2 分 18 秒，约 11 MB）](https://raw.githubusercontent.com/Akatini/AkOCR/main/assets/doc_media/akocr-demo.mp4)

## 截图、贴图与工作台

- **截图**。默认按 `Ctrl+Alt+A`。可以跨屏选取窗口或拖动框选，用方向键微调鼠标位置。按 `C` 复制当前颜色，支持 RGB 和 HSV。选区确定后，坐标从选区左上角算起。
- **编辑与贴图**。截图选区、悬浮贴图和图片工作台都能使用画笔、矩形、箭头、文本和橡皮擦，支持撤销与重做。悬浮贴图可拖动、滚轮缩放、双击关闭，也可以从托盘一次清除全部贴图。
- **图片工作台**。选择文件或按 `Ctrl+V` 粘贴图片。参考图和结果图支持同步缩放、平移。右侧草稿可丢弃或暂存到左侧，暂存可用 `Ctrl+Z` 撤销、用 `Ctrl+Y` 重做。保存时以左侧参考图为准。

![截图时点选窗口，鼠标旁显示采样坐标和 RGB 颜色](assets/doc_media/capture-window.png)

## 识别、译文与译图

| 操作 | 输出 |
| --- | --- |
| **识别** | 提取并复制图片中的文字。独立识别结果窗口支持划选一段文字进行翻译。 |
| **译文** | 结合邻近文字的上下文，输出可复制的目标语言文本。截图工具栏上的对应按钮是「翻译」。 |
| **译图** | 将译文贴回图片，尽量保留原文的位置、角度、颜色和段间留白。空间紧张时会调整字号与行距。 |

![工程交接说明译图前后对照，展示标题、段落和编号清单的回贴效果](assets/doc_media/handover-translation.png)

[划选翻译实拍](assets/doc_media/selection-translation.png) · [倾斜文字译图效果](assets/doc_media/angled-translation.png)

## 模型下载与配置

### 本地文字识别

项目使用 **PP-OCRv5 Server**。从下面分别下载检测模型、识别模型和字典。

| 在「设置 → 文字识别」中选择 | 下载地址 | 文件大小 |
| --- | --- | --- |
| 检测模型（DET） | [PP-OCRv5 Server DET ONNX](https://www.modelscope.cn/models/PaddlePaddle/PP-OCRv5_server_det_onnx/resolve/master/inference.onnx) | 约 88 MB |
| 识别模型（REC） | [PP-OCRv5 Server REC ONNX](https://www.modelscope.cn/models/PaddlePaddle/PP-OCRv5_server_rec_onnx/resolve/master/inference.onnx) | 约 85 MB |
| 识别字典 | [ppocrv5_dict.txt](https://raw.githubusercontent.com/PaddlePaddle/PaddleOCR/main/ppocr/utils/dict/ppocrv5_dict.txt) | 约 74 KB |

两个 ONNX 下载文件都叫 `inference.onnx`。可分别保存为 `PP-OCRv5_server_det_infer.onnx` 和 `PP-OCRv5_server_rec_infer.onnx`，或放在不同目录以免覆盖。字典按原名保存。

打开「设置 → 文字识别」，将「识别来源」设为「本地 OCR」，通过「浏览」将三个文件填入对应栏，然后保存。推理设备选「自动」即可，应用会在可用时采用 DirectML，也可以手动选择 CPU 或 GPU（DirectML）。

### 本地翻译

本地翻译使用经过验证的 **Hy-MT3-1.8B Q4_K_M**。从 [ModelScope 下载 Hy-MT3-1.8B-Q4_K_M.gguf（约 1.35 GB）](https://www.modelscope.cn/models/Tencent-Hunyuan/Hy-MT3-1.8B-GGUF/resolve/master/Hy-MT3-1.8B-Q4_K_M.gguf)。

打开「设置 → 翻译」，选择目标语言，将「翻译服务」设为「本地模型」，在「翻译模型」一栏选择下载的 `.gguf` 文件。监听端口可用默认的 `17860`。点击「保存并启动」可以提前加载模型，状态显示「服务就绪」后即可使用。仅点击底部「保存」时，应用会在首次翻译时启动随附的 `llama-server`。

整图译文和译图的「翻译方式」可选自动、分组或逐块。自动模式下，本地模型逐块翻译，大模型优先分组。

![设置窗口的亮暗对照，两侧展示翻译模型、端口和服务状态](assets/doc_media/settings-themes.png)

「设置 → 全局设置」可选择亮色、暗色或随系统。选中即预览，保存会保留主题。

### 云 OCR 与大模型

- **文字识别**。在「设置 → 文字识别」中把「识别来源」设为「云服务」，选择腾讯云 OCR 或多模态大模型。多模态大模型按 OpenAI 或 Anthropic 兼容协议配置，所选模型需支持输入图片。也可以为多模态识别加上本地 DET 定位。
- **翻译**。在「设置 → 翻译」中将「翻译服务」设为「大模型」，选择 OpenAI 或 Anthropic 兼容协议。两种翻译模板均默认指向 DeepSeek。
- **填写配置**。使用对应页的「编辑 YAML」填写接口参数，再用「编辑密钥」保存凭据。识别和翻译的配置各自生效。 [识别模板](config/ocr.providers.yaml) · [翻译模板](config/translation.providers.yaml)

缺少必要的模型文件或服务配置时，相关按钮会置灰。将鼠标移到按钮上可查看原因。

## 构建与运行

需要 64 位 Windows、CMake 3.15+、支持 C++17 的编译器，以及与编译器匹配的 Qt 6.5+（Widgets、Network）。若 CMake 找不到 Qt，可用 `CMAKE_PREFIX_PATH` 指向 Qt SDK。

```powershell
cmake -B build
cmake --build build --target ak_ocr_desktop
```

启动 `bin/AkOCR.exe`，从系统托盘进入设置。多配置构建的程序位于 `bin/` 下对应的配置子目录。模型文件自行下载，可放在任意目录，再在设置中逐项选择。

## C++ 接口与许可证

项目提供 `OcrEngine`、`TranslationEngine` 和 `OcrApplication`。C++ 调用方可获取文字及可用的坐标、置信度，也可执行文字描框、替换和译图。示例位于 `example/`。 [对外接口说明](document/api/对外接口.md)

项目采用 [Apache License 2.0](LICENSE)。
