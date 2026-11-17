#pragma once
#include <JuceHeader.h>
#include <functional>

namespace FileSyncJob
{
struct Result
{
    bool ok = false, uploaded = false;
    juce::int64 size = 0;
    juce::String error;
};
// Invoked also during hashing / waiting. Return false to cancel.
using Progress = std::function<bool (const juce::String& phase, juce::int64 sent, juce::int64 total)>;
Result run (const juce::String& host, int port, const juce::File& file,
            const juce::String& remoteName, Progress progress);
}
