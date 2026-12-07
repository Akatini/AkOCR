#include <stdio.h>
#include <onnxruntime_c_api.h>

int main(void) {
  const OrtApi* ort = OrtGetApiBase()->GetApi(ORT_API_VERSION);
  printf("ONNX Runtime API version: %u\n", ORT_API_VERSION);
  return 0;
}