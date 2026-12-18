#include "ReaperBridge.h"

JUCE_BEGIN_IGNORE_WARNINGS_GCC_LIKE ("-Wshadow-field-in-constructor", "-Wnon-virtual-dtor", "-Wzero-as-null-pointer-constant")
#include <pluginterfaces/base/ftypes.h>
#include <pluginterfaces/base/funknown.h>
JUCE_END_IGNORE_WARNINGS_GCC_LIKE

namespace reaper
{
    JUCE_BEGIN_IGNORE_WARNINGS_GCC_LIKE ("-Wnon-virtual-dtor", "-Wzero-as-null-pointer-constant")
    using namespace Steinberg;

    // Layout from REAPER's SDK (reaper_vst3_interfaces.h), available since REAPER 5.02.
    class IReaperHostApplication : public FUnknown
    {
    public:
        virtual void* PLUGIN_API getReaperApi (CStringA funcname) = 0;
        virtual void* PLUGIN_API getReaperParent (uint32 w) = 0;  // track(=1), take(=2), project(=3), fxdsp(=4), trackchan(=5)
        virtual void* PLUGIN_API reaperExtended (uint32 call, void* parm1, void* parm2, void* parm3) = 0;
        static const FUID iid;
    };

    DECLARE_CLASS_IID (IReaperHostApplication, 0x79655E36, 0x77EE4267, 0xA573FEF7, 0x4912C27C)
    DEF_CLASS_IID (IReaperHostApplication)
    JUCE_END_IGNORE_WARNINGS_GCC_LIKE
}

using namespace juce;

static reaper::IReaperHostApplication* asHost (void* p) { return static_cast<reaper::IReaperHostApplication*> (p); }

void ReaperBridge::connect (Steinberg::FUnknown* app)
{
    if (app == nullptr)
        return;

    void* obj = nullptr;
    if (app->queryInterface (reaper::IReaperHostApplication::iid, &obj) != Steinberg::kResultOk || obj == nullptr)
        return;

    host = obj;
    auto* h = asHost (host);

    auto get = [h] (const char* name) { return h->getReaperApi (name); };
    fnGetLastTouchedFX   = (bool (*) (int*, int*, int*)) get ("GetLastTouchedFX");
    fnGetTrack           = (void* (*) (void*, int)) get ("GetTrack");
    fnGetMasterTrack     = (void* (*) (void*)) get ("GetMasterTrack");
    fnTrackFX_GetCount   = (int (*) (void*)) get ("TrackFX_GetCount");
    fnTrackFX_GetFXName  = (bool (*) (void*, int, char*, int)) get ("TrackFX_GetFXName");
    fnTrackFX_GetFXGUID  = (void* (*) (void*, int)) get ("TrackFX_GetFXGUID");
    fnGuidToString       = (void (*) (const void*, char*)) get ("guidToString");
    fnTrackFX_GetNumParams = (int (*) (void*, int)) get ("TrackFX_GetNumParams");
    fnTrackFX_GetParamName = (bool (*) (void*, int, int, char*, int)) get ("TrackFX_GetParamName");
    fnTrackFX_GetParamNormalized = (double (*) (void*, int, int)) get ("TrackFX_GetParamNormalized");
    fnTrackFX_SetParamNormalized = (bool (*) (void*, int, int, double)) get ("TrackFX_SetParamNormalized");
    fnTrackFX_FormatParamValueNormalized = (bool (*) (void*, int, int, double, char*, int)) get ("TrackFX_FormatParamValueNormalized");
    fnTrackFX_GetNamedConfigParm = (bool (*) (void*, int, const char*, char*, int)) get ("TrackFX_GetNamedConfigParm");
    fnTrackFX_SetNamedConfigParm = (bool (*) (void*, int, const char*, const char*)) get ("TrackFX_SetNamedConfigParm");
    fnUndo_OnStateChange = (void (*) (const char*)) get ("Undo_OnStateChange");

    // everything below is required; without it we behave as "not in REAPER"
    if (! (fnGetLastTouchedFX && fnGetTrack && fnGetMasterTrack && fnTrackFX_GetCount && fnTrackFX_GetFXName
           && fnTrackFX_GetFXGUID && fnGuidToString && fnTrackFX_GetNumParams && fnTrackFX_GetParamName
           && fnTrackFX_GetParamNormalized && fnTrackFX_SetParamNormalized && fnTrackFX_GetNamedConfigParm
           && fnTrackFX_SetNamedConfigParm))
    {
        host = nullptr;
        fnGetLastTouchedFX = nullptr;
    }
}

void* ReaperBridge::getTrack() const
{
    return host != nullptr ? asHost (host)->getReaperParent (1) : nullptr;
}

int ReaperBridge::getFXCount (void* tr) const
{
    return (isAvailable() && tr != nullptr) ? fnTrackFX_GetCount (tr) : 0;
}

String ReaperBridge::getFXRawName (void* tr, int fx) const
{
    if (! isAvailable() || tr == nullptr) return {};
    char buf[512] = {};
    fnTrackFX_GetFXName (tr, fx, buf, (int) sizeof (buf));
    return String::fromUTF8 (buf);
}

String ReaperBridge::getFXName (void* tr, int fx) const
{
    auto n = getFXRawName (tr, fx);
    // "VST3: Spire (Reveal Sound)" -> "Spire"
    const int colon = n.indexOf (": ");
    if (colon > 0 && colon < 8 && ! n.substring (0, colon).containsChar (' '))
        n = n.substring (colon + 2);
    if (n.endsWithChar (')'))
    {
        const int open = n.lastIndexOfChar ('(');
        if (open > 0) n = n.substring (0, open).trimEnd();
    }
    return n;
}

String ReaperBridge::getFXGuid (void* tr, int fx) const
{
    if (! isAvailable() || tr == nullptr) return {};
    auto* g = fnTrackFX_GetFXGUID (tr, fx);
    if (g == nullptr) return {};
    char buf[64] = {};
    fnGuidToString (g, buf);
    return String (buf);
}

int ReaperBridge::findFXByGuid (void* tr, const String& guid) const
{
    if (guid.isEmpty()) return -1;
    const int n = getFXCount (tr);
    for (int i = 0; i < n; ++i)
        if (getFXGuid (tr, i) == guid)
            return i;
    return -1;
}

int ReaperBridge::getNumParams (void* tr, int fx) const
{
    return (isAvailable() && tr != nullptr) ? fnTrackFX_GetNumParams (tr, fx) : 0;
}

String ReaperBridge::getParamName (void* tr, int fx, int p) const
{
    if (! isAvailable() || tr == nullptr) return {};
    char buf[256] = {};
    fnTrackFX_GetParamName (tr, fx, p, buf, (int) sizeof (buf));
    return String::fromUTF8 (buf);
}

double ReaperBridge::getParamNormalized (void* tr, int fx, int p) const
{
    return (isAvailable() && tr != nullptr) ? fnTrackFX_GetParamNormalized (tr, fx, p) : 0.0;
}

void ReaperBridge::setParamNormalized (void* tr, int fx, int p, double v) const
{
    if (isAvailable() && tr != nullptr)
        fnTrackFX_SetParamNormalized (tr, fx, p, jlimit (0.0, 1.0, v));
}

String ReaperBridge::formatParamValue (void* tr, int fx, int p, double v) const
{
    if (isAvailable() && tr != nullptr && fnTrackFX_FormatParamValueNormalized != nullptr)
    {
        char buf[128] = {};
        if (fnTrackFX_FormatParamValueNormalized (tr, fx, p, jlimit (0.0, 1.0, v), buf, (int) sizeof (buf)) && buf[0] != 0)
            return String::fromUTF8 (buf).trim();
    }
    return String (roundToInt (jlimit (0.0, 1.0, v) * 100.0)) + "%";
}

String ReaperBridge::getConfig (void* tr, int fx, const String& key) const
{
    if (! isAvailable() || tr == nullptr) return {};
    char buf[1024] = {};
    if (fnTrackFX_GetNamedConfigParm (tr, fx, key.toRawUTF8(), buf, (int) sizeof (buf)))
        return String::fromUTF8 (buf);
    return {};
}

bool ReaperBridge::setConfig (void* tr, int fx, const String& key, const String& value) const
{
    if (! isAvailable() || tr == nullptr) return false;
    return fnTrackFX_SetNamedConfigParm (tr, fx, key.toRawUTF8(), value.toRawUTF8());
}

bool ReaperBridge::getLastTouched (Touched& out) const
{
    if (! isAvailable()) return false;
    int tn = 0, fx = 0, p = 0;
    if (! fnGetLastTouchedFX (&tn, &fx, &p))
        return false;
    if ((tn >> 16) != 0)                // item FX
        return false;
    if ((fx & 0x7f000000) != 0)         // input/record FX or inside an FX container
        return false;
    out.track = (tn == 0) ? fnGetMasterTrack (nullptr) : fnGetTrack (nullptr, tn - 1);
    out.fx = fx;
    out.param = p;
    return out.track != nullptr;
}

void ReaperBridge::undoPoint (const String& what) const
{
    if (isAvailable() && fnUndo_OnStateChange != nullptr)
        fnUndo_OnStateChange (what.toRawUTF8());
}
