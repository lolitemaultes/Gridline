// Gridline tests — K-91: a VST3 entry for the ARA SDK's test plug-in (ARATestDocumentController and
// ARATestPlaybackRenderer from third_party/ara/examples, Apache-2.0). The SDK's own VST3 entry needs
// Steinberg's full public.sdk, which Gridline does not vendor; this one is Gridline's own and uses only
// the VST3 interfaces. It behaves like the SDK's: one stereo effect that, bound to an ARA document as a
// playback renderer, plays its playback regions from the host's audio sources (and passes its input
// through otherwise), plus the ARA main factory class. Built for the tests only, never installed.
#include <atomic>
#include <cstring>
#if defined(__APPLE__)
#include <CoreFoundation/CoreFoundation.h>
#endif
#include "pluginterfaces/base/funknown.h"
#include "pluginterfaces/base/ipluginbase.h"
#include "pluginterfaces/vst/ivstaudioprocessor.h"
#include "pluginterfaces/vst/ivstcomponent.h"
#include "pluginterfaces/vst/ivsteditcontroller.h"
#include "pluginterfaces/vst/ivstprocesscontext.h"
#include "pluginterfaces/vst/vstspeaker.h"
#include "ARA_API/ARAVST3.h"
#include "ARA_Library/PlugIn/ARAPlug.h"
#include "ARATestDocumentController.h"
#include "ARATestPlaybackRenderer.h"

using namespace Steinberg;
using namespace Steinberg::Vst;

namespace Steinberg {
namespace Vst {
DEF_CLASS_IID(IComponent)
DEF_CLASS_IID(IAudioProcessor)
DEF_CLASS_IID(IEditController)
}  // namespace Vst
}  // namespace Steinberg
namespace ARA {
DEF_CLASS_IID(IMainFactory)
DEF_CLASS_IID(IPlugInEntryPoint)
DEF_CLASS_IID(IPlugInEntryPoint2)
}  // namespace ARA

namespace {

const FUID kEffectUid(0x47524944, 0x4C494E45, 0x41524154, 0x00000001);
const FUID kFactoryUid(0x47524944, 0x4C494E45, 0x41524154, 0x00000002);

bool same(const TUID a, const FUID& b) { return std::memcmp(a, b.toTUID(), sizeof(TUID)) == 0; }

class RefCounted {
 public:
  virtual ~RefCounted() = default;

 protected:
  uint32 add() { return ++refs_; }
  uint32 rel() {
    const uint32 r = --refs_;
    if (r == 0) delete this;
    return r;
  }

 private:
  std::atomic<uint32> refs_{1};
};

#define ARATEST_REFCOUNT                                  \
  uint32 PLUGIN_API addRef() override { return add(); }  \
  uint32 PLUGIN_API release() override { return rel(); }
#define ARATEST_QI(I)              \
  if (same(iid, I::iid)) {         \
    *obj = static_cast<I*>(this);  \
    addRef();                      \
    return kResultOk;              \
  }

void setString(String128 dst, const char* src) {
  size_t i = 0;
  for (; src[i] && i < 127; ++i) dst[i] = static_cast<TChar>(src[i]);
  dst[i] = 0;
}

class Effect final : public RefCounted,
                     public IComponent,
                     public IAudioProcessor,
                     public IEditController,
                     public ARA::IPlugInEntryPoint,
                     public ARA::IPlugInEntryPoint2 {
 public:
  ARATEST_REFCOUNT
  tresult PLUGIN_API queryInterface(const TUID iid, void** obj) override {
    ARATEST_QI(IComponent)
    ARATEST_QI(IAudioProcessor)
    ARATEST_QI(IEditController)
    ARATEST_QI(ARA::IPlugInEntryPoint)
    ARATEST_QI(ARA::IPlugInEntryPoint2)
    if (same(iid, IPluginBase::iid) || same(iid, FUnknown::iid)) {
      *obj = static_cast<IPluginBase*>(static_cast<IComponent*>(this));
      addRef();
      return kResultOk;
    }
    *obj = nullptr;
    return kNoInterface;
  }
  // IPluginBase
  tresult PLUGIN_API initialize(FUnknown*) override { return kResultOk; }
  tresult PLUGIN_API terminate() override { return kResultOk; }
  // IComponent
  tresult PLUGIN_API getControllerClassId(TUID) override { return kResultFalse; }
  tresult PLUGIN_API setIoMode(IoMode) override { return kResultOk; }
  int32 PLUGIN_API getBusCount(MediaType type, BusDirection) override { return type == kAudio ? 1 : 0; }
  tresult PLUGIN_API getBusInfo(MediaType type, BusDirection dir, int32 index, BusInfo& bus) override {
    if (type != kAudio || index != 0) return kInvalidArgument;
    bus.mediaType = type;
    bus.direction = dir;
    bus.channelCount = 2;
    setString(bus.name, dir == kInput ? "Stereo In" : "Stereo Out");
    bus.busType = kMain;
    bus.flags = BusInfo::kDefaultActive;
    return kResultOk;
  }
  tresult PLUGIN_API getRoutingInfo(RoutingInfo&, RoutingInfo&) override { return kNotImplemented; }
  tresult PLUGIN_API activateBus(MediaType, BusDirection, int32, TBool) override { return kResultOk; }
  tresult PLUGIN_API setActive(TBool state) override {
    if (auto* r = ext_.getPlaybackRenderer<ARATestPlaybackRenderer>()) {
      if (state)
        r->enableRendering(sampleRate_, 2, maxBlock_, true);
      else
        r->disableRendering();
    }
    return kResultOk;
  }
  tresult PLUGIN_API setState(IBStream*) override { return kResultOk; }  // everything lives in the ARA archive
  tresult PLUGIN_API getState(IBStream*) override { return kResultOk; }
  // IAudioProcessor
  tresult PLUGIN_API setBusArrangements(SpeakerArrangement* in, int32 numIns, SpeakerArrangement* out, int32 numOuts) override {
    return numIns == 1 && numOuts == 1 && in[0] == SpeakerArr::kStereo && out[0] == SpeakerArr::kStereo ? kResultTrue : kResultFalse;
  }
  tresult PLUGIN_API getBusArrangement(BusDirection, int32, SpeakerArrangement& arr) override {
    arr = SpeakerArr::kStereo;
    return kResultOk;
  }
  tresult PLUGIN_API canProcessSampleSize(int32 s) override { return s == kSample32 ? kResultTrue : kResultFalse; }
  uint32 PLUGIN_API getLatencySamples() override { return 0; }
  tresult PLUGIN_API setupProcessing(ProcessSetup& s) override {
    sampleRate_ = s.sampleRate;
    maxBlock_ = s.maxSamplesPerBlock;
    return kResultOk;
  }
  tresult PLUGIN_API setProcessing(TBool) override { return kResultOk; }
  uint32 PLUGIN_API getTailSamples() override { return 0; }
  tresult PLUGIN_API process(ProcessData& d) override {
    if (d.numOutputs < 1 || d.outputs[0].numChannels < 1) return kResultOk;
    if (auto* r = ext_.getPlaybackRenderer<ARATestPlaybackRenderer>()) {
      if (!d.processContext) {
        for (int32 c = 0; c < d.outputs[0].numChannels; ++c) std::memset(d.outputs[0].channelBuffers32[c], 0, sizeof(float) * static_cast<size_t>(d.numSamples));
        return kResultOk;
      }
      r->renderPlaybackRegions(d.outputs[0].channelBuffers32, d.processContext->projectTimeSamples, d.numSamples,
                               (d.processContext->state & ProcessContext::kPlaying) != 0);
    } else {
      for (int32 c = 0; c < d.outputs[0].numChannels; ++c)
        std::memcpy(d.outputs[0].channelBuffers32[c], d.numInputs > 0 ? d.inputs[0].channelBuffers32[c] : d.outputs[0].channelBuffers32[c],
                    sizeof(float) * static_cast<size_t>(d.numSamples));
    }
    return kResultOk;
  }
  // IEditController (no parameters, no view)
  tresult PLUGIN_API setComponentState(IBStream*) override { return kResultOk; }
  int32 PLUGIN_API getParameterCount() override { return 0; }
  tresult PLUGIN_API getParameterInfo(int32, ParameterInfo&) override { return kInvalidArgument; }
  tresult PLUGIN_API getParamStringByValue(ParamID, ParamValue, String128) override { return kInvalidArgument; }
  tresult PLUGIN_API getParamValueByString(ParamID, TChar*, ParamValue&) override { return kInvalidArgument; }
  ParamValue PLUGIN_API normalizedParamToPlain(ParamID, ParamValue v) override { return v; }
  ParamValue PLUGIN_API plainParamToNormalized(ParamID, ParamValue v) override { return v; }
  ParamValue PLUGIN_API getParamNormalized(ParamID) override { return 0; }
  tresult PLUGIN_API setParamNormalized(ParamID, ParamValue) override { return kResultOk; }
  tresult PLUGIN_API setComponentHandler(IComponentHandler*) override { return kResultOk; }
  IPlugView* PLUGIN_API createView(FIDString) override { return nullptr; }
  // ARA
  const ARA::ARAFactory* PLUGIN_API getFactory() override { return ARATestDocumentController::getARAFactory(); }
  const ARA::ARAPlugInExtensionInstance* PLUGIN_API bindToDocumentController(ARA::ARADocumentControllerRef) override {
    return nullptr;  // the ARA 1 call: ARA 2 hosts must not make it
  }
  const ARA::ARAPlugInExtensionInstance* PLUGIN_API bindToDocumentControllerWithRoles(ARA::ARADocumentControllerRef dc,
                                                                                       ARA::ARAPlugInInstanceRoleFlags known,
                                                                                       ARA::ARAPlugInInstanceRoleFlags assigned) override {
    return ext_.bindToARA(dc, known, assigned);
  }

 private:
  ARA::PlugIn::PlugInExtension ext_;
  double sampleRate_ = 44100;
  int32 maxBlock_ = 1024;
};

class MainFactory final : public RefCounted, public ARA::IMainFactory {
 public:
  ARATEST_REFCOUNT
  tresult PLUGIN_API queryInterface(const TUID iid, void** obj) override {
    ARATEST_QI(ARA::IMainFactory)
    if (same(iid, FUnknown::iid)) {
      *obj = static_cast<FUnknown*>(this);
      addRef();
      return kResultOk;
    }
    *obj = nullptr;
    return kNoInterface;
  }
  const ARA::ARAFactory* PLUGIN_API getFactory() override { return ARATestDocumentController::getARAFactory(); }
};

class Factory final : public RefCounted, public IPluginFactory2 {
 public:
  ARATEST_REFCOUNT
  tresult PLUGIN_API queryInterface(const TUID iid, void** obj) override {
    ARATEST_QI(IPluginFactory2)
    ARATEST_QI(IPluginFactory)
    if (same(iid, FUnknown::iid)) {
      *obj = static_cast<FUnknown*>(this);
      addRef();
      return kResultOk;
    }
    *obj = nullptr;
    return kNoInterface;
  }
  tresult PLUGIN_API getFactoryInfo(PFactoryInfo* info) override {
    *info = PFactoryInfo{};
    std::strcpy(info->vendor, "ARA SDK Examples");
    info->flags = PFactoryInfo::kUnicode;
    return kResultOk;
  }
  int32 PLUGIN_API countClasses() override { return 2; }
  tresult PLUGIN_API getClassInfo(int32 index, PClassInfo* info) override {
    PClassInfo2 i2{};
    if (getClassInfo2(index, &i2) != kResultOk) return kInvalidArgument;
    std::memcpy(info->cid, i2.cid, sizeof(TUID));
    info->cardinality = i2.cardinality;
    std::strcpy(info->category, i2.category);
    std::strcpy(info->name, i2.name);
    return kResultOk;
  }
  tresult PLUGIN_API getClassInfo2(int32 index, PClassInfo2* info) override {
    if (index < 0 || index > 1) return kInvalidArgument;
    *info = PClassInfo2{};
    std::memcpy(info->cid, (index == 0 ? kEffectUid : kFactoryUid).toTUID(), sizeof(TUID));
    info->cardinality = PClassInfo::kManyInstances;
    std::strcpy(info->category, index == 0 ? kVstAudioEffectClass : kARAMainFactoryClass);
    std::strcpy(info->name, "ARATestPlugIn (Gridline VST3 entry)");
    std::strcpy(info->subCategories, index == 0 ? "Fx|OnlyARA" : "");
    std::strcpy(info->vendor, "ARA SDK Examples");
    std::strcpy(info->version, "2.3.0");
    std::strcpy(info->sdkVersion, "VST 3.8.1");
    return kResultOk;
  }
  tresult PLUGIN_API createInstance(FIDString cid, FIDString iid, void** obj) override {
    *obj = nullptr;
    FUnknown* inst = nullptr;
    if (same(cid, kEffectUid)) inst = static_cast<IComponent*>(new Effect);
    else if (same(cid, kFactoryUid)) inst = static_cast<ARA::IMainFactory*>(new MainFactory);
    if (!inst) return kNoInterface;
    const tresult r = inst->queryInterface(iid, obj);
    inst->release();
    return r;
  }
};

}  // namespace

extern "C" {
SMTG_EXPORT_SYMBOL IPluginFactory* PLUGIN_API GetPluginFactory() { return new Factory; }
#if defined(__APPLE__)
SMTG_EXPORT_SYMBOL bool bundleEntry(CFBundleRef) { return true; }
SMTG_EXPORT_SYMBOL bool bundleExit() { return true; }
#else
SMTG_EXPORT_SYMBOL bool ModuleEntry(void*) { return true; }
SMTG_EXPORT_SYMBOL bool ModuleExit() { return true; }
#endif
}
