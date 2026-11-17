#include "files/FileSyncJob.h"
#include "nodes/FirmwareBundle.h"
#include "nodes/FxSettings.h"
#include <iostream>
int main (int argc, char** argv)
{
    if (argc == 2 && juce::String (argv[1]) == "--fx-settings-test")
    {
        auto config = mapa_fx_defaults();
        config.hpf_hz = 180; config.lpf_hz = 12500;
        config.eq[1] = { 2300, -5.5f, 1.25f };
        config.delay = config.limiter = 1;
        config.delay_ms = 317; config.mix = .41f; config.feedback = .67f;
        config.ceiling_db = -3.5f;
        config.reverb=1;config.reverb_decay=4.3f;config.reverb_damping=.71f;
        config.reverb_mix=.35f;config.reverb_predelay=72;config.eq_on=0;config.modules=MAPA_FX_REVERB|MAPA_FX_EQ;
        auto loaded = FxSettings::fromVar (juce::JSON::parse (juce::JSON::toString (FxSettings::toVar (config))));
        if (! mapa_fx_equal (&loaded, &config)) return 1;
        auto broken = FxSettings::toVar (config);
        broken.getDynamicObject()->setProperty ("feedback", 3.0);
        loaded = FxSettings::fromVar (broken);
        const auto defaults = mapa_fx_defaults();
        if (! mapa_fx_equal (&loaded, &defaults)) return 1;
        loaded = FxSettings::fromVar ({});
        if (! mapa_fx_equal (&loaded, &defaults)) return 1;
        std::cout << "FX session JSON: round-trip, old session and invalid settings OK" << std::endl;
        return 0;
    }
    if (argc == 4 && juce::String (argv[1]) == "--firmware-bundle")
    {
        // Lit un dossier build et renvoie en JSON ce que le panneau USB enverrait au flash ; flux zlib écrits dans argv[3].
        FirmwareBundle bundle;
        juce::String error;
        auto* report = new juce::DynamicObject();
        const auto cwd = juce::File::getCurrentWorkingDirectory();
        if (! FirmwareBundle::load (cwd.getChildFile (juce::String::fromUTF8 (argv[2])), bundle, error))
        {
            report->setProperty ("ok", false);
            report->setProperty ("error", error);
            std::cout << juce::JSON::toString (juce::var (report)) << std::endl;
            return 1;
        }
        juce::Array<juce::var> list;
        for (auto& image : bundle.images)
        {
            auto* item = new juce::DynamicObject();
            item->setProperty ("offset", (juce::int64) image.offset);
            item->setProperty ("name", juce::String (image.name));
            item->setProperty ("size", (juce::int64) image.data.size());
            item->setProperty ("md5", juce::String (image.md5));
            const auto z = cwd.getChildFile (juce::String::fromUTF8 (argv[3])).getChildFile (juce::String (image.name) + ".z");
            if (! image.deflated.empty()) z.replaceWithData (image.deflated.data(), image.deflated.size());
            item->setProperty ("deflated", image.deflated.empty() ? juce::String() : z.getFullPathName());
            list.add (juce::var (item));
        }
        report->setProperty ("ok", true);
        report->setProperty ("flashSize", (juce::int64) bundle.flashSize);
        report->setProperty ("version", bundle.version);
        report->setProperty ("summary", bundle.summary());
        report->setProperty ("images", list);
        std::cout << juce::JSON::toString (juce::var (report)) << std::endl;
        return 0;
    }
    if (argc < 5) return 2;
    const auto started = juce::Time::getMillisecondCounterHiRes();
    const auto timeout = argc > 5 ? juce::String (argv[5]).getIntValue() : 0;
    auto r = FileSyncJob::run (argv[1], juce::String (argv[2]).getIntValue(), juce::File (juce::String::fromUTF8 (argv[3])), juce::String::fromUTF8 (argv[4]),
        [&] (const juce::String&, juce::int64, juce::int64) {
            return timeout == 0 || juce::Time::getMillisecondCounterHiRes() - started < timeout;
        });
    auto* obj = new juce::DynamicObject;
    obj->setProperty ("ok", r.ok); obj->setProperty ("uploaded", r.uploaded);
    obj->setProperty ("size", r.size); obj->setProperty ("error", r.error);
    std::cout << juce::JSON::toString (juce::var (obj), true) << std::endl;
    return r.ok ? 0 : 1;
}
