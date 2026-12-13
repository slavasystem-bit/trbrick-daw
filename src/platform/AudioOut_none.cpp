// No native sound output on this system (see AudioOut.h): Open always fails and main.cpp uses SDL.
#include "platform/AudioOut.h"

namespace t8::audioout {
struct NativeOutput::Impl {};
NativeOutput::NativeOutput() : impl_(new Impl) {}
NativeOutput::~NativeOutput() = default;
bool NativeOutput::Open(const std::string&, int, int, Callback, void*) { return false; }
void NativeOutput::Close() {}
bool NativeOutput::Start() { return false; }
bool NativeOutput::IsOpen() const { return false; }
bool NativeOutput::Running() const { return false; }
int NativeOutput::Rate() const { return 0; }
int NativeOutput::Frames() const { return 0; }
bool NativeOutput::TakeSystemOutputChanged() { return false; }
std::vector<std::string> NativeOutput::ListOutputs() { return {}; }
} // namespace t8::audioout
