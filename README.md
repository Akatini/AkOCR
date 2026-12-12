## 补齐模型
### 1. 检测与识别模型
https://huggingface.co/bluecopa/paddleocr-v5-onnx
```txt
├── assets\
│   └── models\
│       ├── PP-OCRv5_server_det_infer.onnx
│       ├── PP-OCRv5_server_rec_infer.onnx
│       └── ppocrv5_dict.txt
```
### 2. 翻译模型
https://huggingface.co/tencent/Hy-MT3-1.8B-GGUF/resolve/main/Hy-MT3-1.8B-Q4_K_M.gguf
```txt
├── assets\
│   └── models\
│       └── Hy-MT3-1.8B-Q4_K_M.gguf
```

## 项目简介

ak_ocr 是一个 Windows 平台的OCR工具。它的目标是提供方便的接口，对于图片、文档等资源进行识别、翻译等功能，可以通过本地模型调用、专用云端API、多模态大模型实现，并且可以应用于cpu场景（gpu肯定效果更好）。项目目前仍在开发中，部分功能（如本地翻译）尚未完成。

## 主要功能

- **本地识别**：使用本地模型离线识别，不需要联网。
- **云端识别**：调用腾讯云等 OCR 服务，需要联网并填写密钥。
- **多模态识别**：通过兼容 Chat Completions 的大模型服务（如 DeepSeek）识别图片文字，目前只返回文本，不返回坐标。
- **文字替换**：可对倾斜的文字进行识别，并且可以把图片中的某段文字替换成新内容，并替换为原来的角度和大小。
- **其他功能**：目前还在继续开发

## 如何配置（暂时如此，后续会改）

配置文件统一放在项目根目录的 `config/` 下，使用 YAML 格式。首次使用需要自己创建两个文件：

| 文件 | 内容 |
| --- | --- |
| `config/ocr.yaml` | 密钥类信息。腾讯云：`secret_id`、`secret_key`、`region`、`timeout_seconds`；多模态服务：`api_key`、`timeout_seconds` |
| `config/ocr.providers.yaml` | 服务接入信息。腾讯云：`host`、`action`、`api_version`；多模态服务：`base_url`、`model`，可选 `temperature`、`max_tokens`、`thinking` |

几点说明：

- 配置分为 `ocr_services`（腾讯云这类 OCR 服务）和 `multimodal`（DeepSeek 这类大模型服务）两类，每类下面可以写多个带名字的实例。
- `ocr.providers.yaml` 中每个实例要写 `protocol`：`ocr_services` 用 `tencent_ocr`，`multimodal` 用 `chat_completions`。
- 如果存在 `config/ocr.dev.yaml`，会优先使用它，方便开发时覆盖正式配置。
- 密钥只保存在本地，请不要提交到版本库。

`config/ocr.yaml` 示例：

```yaml
ocr_services:
  tencent:
    secret_id: "<你的 SecretId>"
    secret_key: "<你的 SecretKey>"
    region: ""
    timeout_seconds: 15
multimodal:
  deepseek:
    api_key: "<你的 API Key>"
    timeout_seconds: 30
```

`config/ocr.providers.yaml` 示例：

```yaml
ocr_services:
  tencent:
    protocol: tencent_ocr
    host: ocr.tencentcloudapi.com
    action: GeneralAccurateOCR
    api_version: "2018-11-19"
multimodal:
  deepseek:
    protocol: chat_completions
    base_url: https://api.deepseek.com
    model: deepseek-flash
```

## 接口

对外主要提供类，详细说明请直接看对应头文件：

- `OcrEngine`（`src/ocr/engine.h`）：识别引擎，按使用方式创建：
  - `OcrEngine::local(...)`：本地识别；
  - `OcrEngine::tencent_cloud(...)`：腾讯云识别；
  - `OcrEngine::multimodal(...)` / `OcrEngine::multimodal_with_detector(...)`：多模态识别；
  - `recognize(image_path)` 返回一页识别结果；`active_device()` 和 `rec_worker_count()` 用于查看当前运行状态。
- `OcrApplication`（`src/app/ocr_application.h`）：把识别和编辑组合起来使用：
  - `recognize_image(path)`：识别一张图片；
  - `replace_image_text(...)`：替换识别结果中的指定文字，返回修改后的图片。
..............没开发完
`example/` 目录下的程序可以直接运行，也可以作为接入参考：`image_text_edit`（识别并替换文字）、`ocr_benchmark`（性能测试）、`tencent_ocr`、`multimodal_ocr`、`ocr_deskew`。

## 构建与运行

需要 Windows、CMake 3.15 以上和支持 C++17 的编译器。

```powershell
cmake -S . -B build
cmake --build build
```

- 构建产物输出到 `bin/`，构建时会自动把 `onnxruntime.dll` 复制过去。
- 运行前请按上方“补齐模型”一节放好模型文件。
- 程序会根据可执行文件的位置查找项目目录，请保持 `bin/`、`assets/`、`config/` 的相对位置不变。
- 首次构建需要联网下载 yaml-cpp 和 nlohmann/json；运行时只有使用云端或多模态识别才需要网络。

## 当前状态

- 项目仍在开发中，接口和配置格式可能还会调整。
- 本地识别目前以 CPU 为主；如需 GPU 加速，需要替换为支持 DirectML 的 ONNX Runtime 版本。
- 多模态识别只返回文字内容，不提供文字位置。
- 本地翻译、文档处理等多项功能尚未完成。
