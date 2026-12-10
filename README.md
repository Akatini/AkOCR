补齐模型
https://huggingface.co/bluecopa/paddleocr-v5-onnx
```txt
├── assets\
│   └── models\
│       ├── PP-OCRv5_server_det_infer.onnx
│       ├── PP-OCRv5_server_rec_infer.onnx
│       └── ppocrv5_dict.txt
```

## 腾讯云 OCR 配置

把 [config/ocr.example.yaml](config/ocr.example.yaml) 复制为 `config/ocr.yaml`，填入腾讯云 `SecretId` 和 `SecretKey`。通用文字识别（高精度版）的地域可留空。实际配置文件由 Git 忽略。

C++ 调用方可以用 `YamlConfigStore("config/ocr.yaml")` 读取和保存 `OcrConfig`。
