#pragma once

#include <onnxruntime_c_api.h>

OrtStatus *det_print_model_info(const OrtApi *ort, OrtSession *session);
