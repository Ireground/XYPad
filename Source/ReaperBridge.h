#pragma once
#include <juce_core/juce_core.h>

//==============================================================================
/*  Access to REAPER's API from inside the VST3.

    REAPER hands VST3 plug-ins an IReaperHostApplication object, which gives us
    REAPER's scripting functions (the same ones Lua scripts use). With them the
    plug-in can create parameter links on its own track - no script needed.

    Every call here must happen on the message thread.
*/
namespace Steinberg { class FUnknown; }

class ReaperBridge
{
public:
    void connect (Steinberg::FUnknown* hostApplication);   // from setIHostApplication
    bool isAvailable() const { return host != nullptr && fnGetLastTouchedFX != nullptr; }

    // ---- track / FX -------------------------------------------------------
    void* getTrack() const;                                 // the track this MacroRack sits on
    int   getFXCount (void* track) const;
    juce::String getFXName (void* track, int fx) const;     // cleaned ("Spire")
    juce::String getFXRawName (void* track, int fx) const;
    juce::String getFXGuid (void* track, int fx) const;
    int   getNumParams (void* track, int fx) const;
    juce::String getParamName (void* track, int fx, int param) const;
    double getParamNormalized (void* track, int fx, int param) const;
    void  setParamNormalized (void* track, int fx, int param, double v) const;
    juce::String formatParamValue (void* track, int fx, int param, double v) const;
    juce::String getConfig (void* track, int fx, const juce::String& key) const;
    bool  setConfig (void* track, int fx, const juce::String& key, const juce::String& value) const;
    int   findFXByGuid (void* track, const juce::String& guid) const;

    struct Touched { void* track = nullptr; int fx = -1; int param = -1; };
    bool  getLastTouched (Touched& out) const;              // only main-chain track FX

    void  undoPoint (const juce::String& what) const;

private:
    void* host = nullptr;   // reaper::IReaperHostApplication*

    bool  (*fnGetLastTouchedFX) (int*, int*, int*) = nullptr;
    void* (*fnGetTrack) (void*, int) = nullptr;
    void* (*fnGetMasterTrack) (void*) = nullptr;
    int   (*fnTrackFX_GetCount) (void*) = nullptr;
    bool  (*fnTrackFX_GetFXName) (void*, int, char*, int) = nullptr;
    void* (*fnTrackFX_GetFXGUID) (void*, int) = nullptr;
    void  (*fnGuidToString) (const void*, char*) = nullptr;
    int   (*fnTrackFX_GetNumParams) (void*, int) = nullptr;
    bool  (*fnTrackFX_GetParamName) (void*, int, int, char*, int) = nullptr;
    double (*fnTrackFX_GetParamNormalized) (void*, int, int) = nullptr;
    bool  (*fnTrackFX_SetParamNormalized) (void*, int, int, double) = nullptr;
    bool  (*fnTrackFX_FormatParamValueNormalized) (void*, int, int, double, char*, int) = nullptr;
    bool  (*fnTrackFX_GetNamedConfigParm) (void*, int, const char*, char*, int) = nullptr;
    bool  (*fnTrackFX_SetNamedConfigParm) (void*, int, const char*, const char*) = nullptr;
    void  (*fnUndo_OnStateChange) (const char*) = nullptr;
};
