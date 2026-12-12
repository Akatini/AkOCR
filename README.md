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



## OCR 配置

配置结构定义在 `src/config/ocr_config.h`，由 `src/config/yaml_config_store.*` 基于 yaml-cpp（CMake FetchContent 自动拉取 0.9.0）读取，本地配置文件放在 `config/` 目录。

### 配置文件

| 文件 | 内容 | 是否入库 |
| --- | --- | --- |
| `config/ocr.yaml` | 腾讯云密钥：`secret_id`、`secret_key`、`region`、`timeout_seconds` | 否（`.gitignore` 排除） |
| `config/ocr.dev.yaml` | 开发环境覆盖文件，存在时优先于 `ocr.yaml` | 否 |
| `config/ocr.providers.yaml` | 服务端点：`host`、`action`、`api_version`（均必填） | 否 |

加载入口：

- `load_ocr_config(config_dir)`：`ocr.dev.yaml` 存在时读它，否则回退 `ocr.yaml`；
- `load_ocr_providers_config(config_dir)`：固定读取 `ocr.providers.yaml`。

`ocr.yaml` 示例：

```yaml
tencent_ocr:
  secret_id: "<你的 SecretId>"
  secret_key: "<你的 SecretKey>"
  region: ""
  timeout_seconds: 15
```

`ocr.providers.yaml` 示例：

```yaml
tencent_ocr:
  host: ocr.tencentcloudapi.com
  action: GeneralAccurateOCR
  api_version: "2018-11-19"
```

### C++ 结构

| 结构体 | 字段 |
| --- | --- |
| `TencentOcrConfig` | `secret_id`、`secret_key`、`region`（string）；`timeout_seconds`（int，默认 15，必须为正） |
| `OcrConfig` | `tencent_ocr`：`TencentOcrConfig` |
| `TencentOcrProviderConfig` | `host`、`action`、`api_version` |
| `OcrProvidersConfig` | `tencent_ocr`：`TencentOcrProviderConfig` |

### 使用方式

```cpp
#include "config/yaml_config_store.h"

auto config = load_ocr_config("config");          // 优先 ocr.dev.yaml
auto engine = OcrEngine::tencent_cloud(config.tencent_ocr);

YamlConfigStore store("config/ocr.yaml");         // 按路径读写
OcrConfig current = store.load();
store.save(current);                              // 原子保存
```

### 校验与保存

- `load()` 校验 `timeout_seconds > 0`，否则抛 `std::invalid_argument`；YAML 语法错误会带行号抛 `std::runtime_error`；
- `save()` 先在配置目录下创建随机临时目录写入，再通过 `std::filesystem::rename` 原子替换目标文件，避免写入中断损坏配置；
- `ocr.providers.yaml` 的 `host`、`action`、`api_version` 为必填字段，缺失会直接报错。

### 安全注意

密钥只保存在本地 `config/ocr.yaml`，不要提交进版本库；如果曾经提交过，请立即在腾讯云控制台禁用并轮换该 SecretId/SecretKey。
