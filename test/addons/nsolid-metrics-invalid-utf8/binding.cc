#include <assert.h>
#include <node.h>
#include <node_buffer.h>
#include <nsolid.h>
#include <uv.h>

static void Metrics(const v8::FunctionCallbackInfo<v8::Value>& args) {
  assert(node::Buffer::HasInstance(args[0]));
  const std::string input(node::Buffer::Data(args[0]),
                          node::Buffer::Length(args[0]));
  char title[512];
  assert(0 == uv_get_process_title(title, sizeof(title)));
  assert(0 == uv_set_process_title(input.c_str()));
  node::nsolid::ProcessMetrics metrics;
  const int err = metrics.Update();
  assert(0 == uv_set_process_title(title));
  assert(0 == err);
  const std::string json = metrics.toJSON();
  args.GetReturnValue().Set(
      v8::String::NewFromUtf8(args.GetIsolate(), json.c_str())
          .ToLocalChecked());
}

NODE_MODULE_INIT(/* exports, module, context */) {
  NODE_SET_METHOD(exports, "metrics", Metrics);
}
