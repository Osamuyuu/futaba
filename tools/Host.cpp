// Test host: loads the built VST3 through JUCE's VST3 hosting (several instances in this one process),
// sets parameters by name, runs WAV files through them block by block in lock-step, writes float WAVs.
//
// usage: TestHost plugin.vst3 --inst in.wav out.wav [Name=Value ...] [--sc sc.wav]
//                             [--inst in2.wav out2.wav ...]          (more instances, same sample rate)
//                             [--block N] [--random] [--double] [--state] [--diag dir]
//                             [--change seconds Name=Value]          (instance 1, while running; repeatable)
//                             [--then in.wav out.wav]                (instance 1 again afterwards, re-prepared)
//                             [--recreate N]                         (delete / re-create instance 2 N times while running)
//                             [--editor]
// "Name=@0.25" sets the normalised value, "Name=Value" goes through the plug-in's text parser.
// Paths may hold any characters. Exit code 0 = every output file has been written.
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_audio_processors/juce_audio_processors.h>

#include <cmath>
#include <cstdlib>
#include <iostream>
#include <random>
#include <string>
#include <vector>

using namespace juce;

static void say (const String& s) { std::cout << s.toStdString() << std::endl; }

#if JUCE_WINDOWS
std::vector<std::string> toolArguments();     // tools/HostArgs.cpp: the command line as UTF-8 (main()'s argv is in the system code page)
#endif

static StringArray commandLine ([[maybe_unused]] int argc, [[maybe_unused]] char* argv[])
{
    StringArray a;
   #if JUCE_WINDOWS
    for (const auto& s : toolArguments())
        a.add (String::fromUTF8 (s.c_str()));
   #else
    for (int i = 0; i < argc; ++i)
        a.add (String::fromUTF8 (argv[i]));
   #endif
    return a;
}

struct Inst
{
    String inPath, outPath, scPath;
    StringPairArray params;
    AudioBuffer<float> in, sc, out;
    int nCh = 2, nSc = 0;
    std::unique_ptr<AudioPluginInstance> plug;
};

static bool readWav (AudioFormatManager& afm, const String& path, AudioBuffer<float>& buf, double& sr)
{
    std::unique_ptr<AudioFormatReader> reader (afm.createReaderFor (File (path)));
    if (reader == nullptr) { say ("cannot read " + path); return false; }
    sr = reader->sampleRate;
    buf.setSize ((int) reader->numChannels, (int) reader->lengthInSamples);
    reader->read (&buf, 0, buf.getNumSamples(), 0, true, true);
    return true;
}

static bool writeWav (const String& path, const AudioBuffer<float>& buf, double sr)
{
    File f (path);
    f.deleteFile();
    auto stream = std::make_unique<FileOutputStream> (f);
    if (! stream->openedOk()) { say ("cannot write " + path); return false; }
    std::unique_ptr<OutputStream> os = std::move (stream);
    WavAudioFormat wav;
    auto writer = wav.createWriterFor (os, AudioFormatWriterOptions{}.withSampleRate (sr)
                                                                     .withNumChannels (buf.getNumChannels())
                                                                     .withBitsPerSample (32)
                                                                     .withSampleFormat (AudioFormatWriterOptions::SampleFormat::floatingPoint));
    if (writer == nullptr) { say ("cannot write " + path); return false; }
    if (! writer->writeFromAudioSampleBuffer (buf, 0, buf.getNumSamples())) { say ("cannot write " + path); return false; }
    return true;
}

static void setParams (AudioPluginInstance& p, const StringPairArray& params, bool verbose)
{
    StringArray used;
    for (auto* prm : p.getParameters())
    {
        const String name = prm->getName (100);
        if (params.containsKey (name))
        {
            const String v = params[name];
            prm->setValueNotifyingHost (v.startsWithChar ('@') ? v.substring (1).getFloatValue() : prm->getValueForText (v));
            used.add (name);
            if (verbose)
                say ("  set " + name + " -> " + prm->getCurrentValueAsText());
        }
    }
    for (auto& k : params.getAllKeys())
        if (! used.contains (k))
            say ("  UNKNOWN PARAMETER: " + k);
}

static bool setLayout (AudioPluginInstance& p, int nCh, int& nSc)
{
    AudioProcessor::BusesLayout layout;
    const auto set = nCh == 1 ? AudioChannelSet::mono() : AudioChannelSet::stereo();
    layout.inputBuses.add (set);
    layout.outputBuses.add (set);
    if (p.getBusCount (true) > 1)
        layout.inputBuses.add (nSc == 0 ? AudioChannelSet::disabled() : (nSc == 1 ? AudioChannelSet::mono() : AudioChannelSet::stereo()));
    if (p.setBusesLayout (layout))
        return true;
    // Audio Units cannot switch an input bus off: keep the sidechain bus on (the caller feeds it silence),
    // which is what an unconnected sidechain is for the plug-in anyway
    if (nSc == 0 && p.getBusCount (true) > 1)
    {
        layout.inputBuses.getReference (1) = set;
        if (p.setBusesLayout (layout))
        {
            nSc = set.size();
            return true;
        }
    }
    return false;
}

int main (int mainArgc, char* mainArgv[])
{
    ScopedJuceInitialiser_GUI init;
    const auto argv = commandLine (mainArgc, mainArgv);
    const int argc = argv.size();
    if (argc < 5) { say ("usage: TestHost plugin.vst3 --inst in.wav out.wav [Name=Value ...] ..."); return 1; }

    const String pluginPath (argv[1]);
    OwnedArray<Inst> insts;
    int block = 512, recreate = 0;
    bool randomBlocks = false, stateTest = false, useDouble = false, editorTest = false;
    String thenIn, thenOut, diagDir;
    struct Change { double t; String name, value; bool done = false; };
    Array<Change> changes;

    for (int i = 2; i < argc; ++i)
    {
        const String a (argv[i]);
        if (a == "--inst" && i + 2 < argc)        { auto* in = insts.add (new Inst()); in->inPath = argv[++i]; in->outPath = argv[++i]; }
        else if (a == "--sc" && i + 1 < argc)     { if (auto* l = insts.getLast()) l->scPath = argv[++i]; }
        else if (a == "--block" && i + 1 < argc)  block = String (argv[++i]).getIntValue();
        else if (a == "--random")                 randomBlocks = true;
        else if (a == "--double")                 useDouble = true;
        else if (a == "--state")                  stateTest = true;
        else if (a == "--editor")                 editorTest = true;
        else if (a == "--diag" && i + 1 < argc)   diagDir = argv[++i];
        else if (a == "--recreate" && i + 1 < argc) recreate = String (argv[++i]).getIntValue();
        else if (a == "--then" && i + 2 < argc)   { thenIn = argv[++i]; thenOut = argv[++i]; }
        else if (a == "--change" && i + 2 < argc)
        {
            Change c;
            c.t = String (argv[++i]).getDoubleValue();
            const String kv (argv[++i]);
            c.name = kv.upToFirstOccurrenceOf ("=", false, false);
            c.value = kv.fromFirstOccurrenceOf ("=", false, false);
            changes.add (c);
        }
        else if (a.contains ("=") && insts.size() > 0)
            insts.getLast()->params.set (a.upToFirstOccurrenceOf ("=", false, false), a.fromFirstOccurrenceOf ("=", false, false));
    }
    if (insts.isEmpty()) { say ("no --inst"); return 1; }

    AudioFormatManager afm;
    afm.registerBasicFormats();
    double sr = 0.0;
    int len = 0;
    for (auto* in : insts)
    {
        double s = 0.0;
        if (! readWav (afm, in->inPath, in->in, s)) return 2;
        if (sr != 0.0 && s != sr) { say ("sample rates differ"); return 2; }
        sr = s;
        in->nCh = in->in.getNumChannels();
        len = jmax (len, in->in.getNumSamples());
        if (in->scPath.isNotEmpty())
        {
            if (! readWav (afm, in->scPath, in->sc, s)) return 2;
            in->nSc = jmin (2, in->sc.getNumChannels());
        }
    }
    for (auto* in : insts)
    {
        in->in.setSize (in->nCh, len, true, true, false);
        if (in->nSc > 0) in->sc.setSize (in->nSc, len, true, true, false);
        in->out.setSize (in->nCh, len);
        in->out.clear();
    }

    if (diagDir.isNotEmpty())
    {
       #if JUCE_WINDOWS
        _putenv_s ("FUTABA_DIAG_DIR", diagDir.toRawUTF8());
       #else
        setenv ("FUTABA_DIAG_DIR", diagDir.toRawUTF8(), 1);
       #endif
    }

    AudioPluginFormatManager pfm;
    addDefaultFormatsToManager (pfm);
    OwnedArray<PluginDescription> types;
    for (auto* f : pfm.getFormats())
        if (f->fileMightContainThisPluginType (pluginPath))
            f->findAllTypesForFile (types, pluginPath);
    if (types.isEmpty()) { say ("SCAN FAILED"); return 3; }
    say ("format: " + types[0]->pluginFormatName);

    String err;
    auto create = [&] (Inst& in) -> bool
    {
        in.plug = pfm.createPluginInstance (*types[0], sr, block, err);
        if (in.plug == nullptr) { say ("CREATE FAILED: " + err); return false; }
        const int wantedSc = in.nSc;
        const bool layoutOk = setLayout (*in.plug, in.nCh, in.nSc);
        if (layoutOk && in.nSc != wantedSc)
        {
            in.sc.setSize (in.nSc, in.in.getNumSamples());
            in.sc.clear();
            say ("sidechain bus cannot be switched off in this format: feeding it silence");
        }
        if (! layoutOk) { say ("LAYOUT FAILED for " + String (in.nCh) + " ch, sidechain " + String (in.nSc)); return false; }
        if (useDouble && in.plug->supportsDoublePrecisionProcessing())
            in.plug->setProcessingPrecision (AudioProcessor::doublePrecision);
        in.plug->setNonRealtime (true);
        return true;
    };
    auto prepare = [&] (Inst& in, double rate)
    {
        in.plug->prepareToPlay (rate, block);
        // VST3 parameter changes reach the processor with the next process call:
        // run one silent block, then prepare again so processing starts from the final settings. (releaseResources()
        // first: JUCE's VST3 hosting ignores a prepareToPlay() with the same rate and block size while the plug-in is
        // active, and the render would start one block late in the split's 256-sample grid)
        const int nBuf = in.nCh + in.nSc;
        MidiBuffer m;
        if (in.plug->isUsingDoublePrecision()) { AudioBuffer<double> s (nBuf, block); s.clear(); in.plug->processBlock (s, m); }
        else                                   { AudioBuffer<float> s (nBuf, block);  s.clear(); in.plug->processBlock (s, m); }
        in.plug->releaseResources();
        in.plug->prepareToPlay (rate, block);
    };

    for (auto* in : insts)
        if (! create (*in)) return 4;
    say ("loaded: " + insts[0]->plug->getName() + " | vendor " + types[0]->manufacturerName + " | version " + types[0]->version
         + " | category " + types[0]->category + " | parameters " + String (insts[0]->plug->getParameters().size())
         + " | double precision " + String (insts[0]->plug->supportsDoublePrecisionProcessing() ? "supported" : "no"));

    for (int k = 0; k < insts.size(); ++k)
    {
        say ("instance " + String (k + 1) + ":");
        setParams (*insts[k]->plug, insts[k]->params, true);
    }
    MessageManager::getInstance()->runDispatchLoopUntil (150);   // lets "all instances" settings travel
    for (int k = 0; k < insts.size(); ++k)
    {
        prepare (*insts[k], sr);
        MessageManager::getInstance()->runDispatchLoopUntil (50);
        say ("instance " + String (k + 1) + " latency: " + String (insts[k]->plug->getLatencySamples()) + " samples @ " + String (sr)
             + " Hz, " + String (insts[k]->nCh) + " ch, block " + String (block) + (randomBlocks ? " (random sizes)" : "")
             + (insts[k]->nSc > 0 ? ", sidechain " + String (insts[k]->nSc) + " ch" : String())
             + (insts[k]->plug->isUsingDoublePrecision() ? ", double precision" : ""));
    }

    {
        // a value text that ends in the unit, and the unit once more as the parameter's label (VST3: the units field)
        int twice = 0;
        String which;
        for (auto* p : insts[0]->plug->getParameters())
        {
            const auto label = p->getLabel().trim();
            if (label.isNotEmpty() && p->getText (0.5f, 100).trimEnd().endsWith (label))
            {
                if (++twice <= 3)
                    which << " " << p->getName (100) << " (" << p->getText (0.5f, 100) << " + " << label << ")";
            }
        }
        say ("units reported twice: " + String (twice) + which);
    }

    auto run = [&] (Inst& in, AudioBuffer<float>& bufF, AudioBuffer<double>& bufD, int pos, int n)
    {
        const int nBuf = in.nCh + in.nSc;
        MidiBuffer midi;
        if (in.plug->isUsingDoublePrecision())
        {
            bufD.setSize (nBuf, n, false, false, true);
            for (int c = 0; c < in.nCh; ++c)
                for (int i = 0; i < n; ++i) bufD.setSample (c, i, (double) in.in.getSample (c, pos + i));
            for (int c = 0; c < in.nSc; ++c)
                for (int i = 0; i < n; ++i) bufD.setSample (in.nCh + c, i, (double) in.sc.getSample (c, pos + i));
            in.plug->processBlock (bufD, midi);
            for (int c = 0; c < in.nCh; ++c)
                for (int i = 0; i < n; ++i) in.out.setSample (c, pos + i, (float) bufD.getSample (c, i));
        }
        else
        {
            bufF.setSize (nBuf, n, false, false, true);
            for (int c = 0; c < in.nCh; ++c) bufF.copyFrom (c, 0, in.in, c, pos, n);
            for (int c = 0; c < in.nSc; ++c) bufF.copyFrom (in.nCh + c, 0, in.sc, c, pos, n);
            in.plug->processBlock (bufF, midi);
            for (int c = 0; c < in.nCh; ++c) in.out.copyFrom (c, pos, bufF, c, 0, n);
        }
    };

    AudioBuffer<float> bufF;
    AudioBuffer<double> bufD;
    std::mt19937 rng (1234);
    int recreated = 0;
    const int recreateEvery = recreate > 0 ? jmax (1, len / (recreate + 1)) : 0;
    int nextRecreate = recreateEvery;
    const double t0 = Time::getMillisecondCounterHiRes();
    for (int pos = 0; pos < len;)
    {
        for (auto& c : changes)
        {
            if (! c.done && pos >= (int) (c.t * sr))
            {
                StringPairArray one;
                one.set (c.name, c.value);
                setParams (*insts[0]->plug, one, false);
                c.done = true;
            }
        }
        if (recreate > 0 && insts.size() > 1 && pos >= nextRecreate && recreated < recreate)
        {
            auto& in = *insts[1];
            in.plug->releaseResources();
            in.plug.reset();
            MessageManager::getInstance()->runDispatchLoopUntil (5);
            if (! create (in)) return 4;
            setParams (*in.plug, in.params, false);
            prepare (in, sr);
            ++recreated;
            nextRecreate += recreateEvery;
        }
        int n = randomBlocks ? (int) (rng() % (uint32) block) + 1 : block;
        n = jmin (n, len - pos);
        for (auto* in : insts)
            run (*in, bufF, bufD, pos, n);
        pos += n;
    }
    const double ms = Time::getMillisecondCounterHiRes() - t0;
    say ("processed " + String (len / sr, 2) + " s x " + String (insts.size()) + " instance(s) in " + String (ms, 1) + " ms  ("
         + String (len / sr * 1000.0 * insts.size() / ms, 1) + "x realtime per instance)"
         + (recreate > 0 ? ", instance 2 re-created " + String (recreated) + " times" : String()));

    for (int k = 0; k < insts.size(); ++k)
    {
        auto& in = *insts[k];
        int nonFinite = 0;
        float peakOut = 0.0f;
        for (int c = 0; c < in.nCh; ++c)
            for (int i = 0; i < len; ++i)
            {
                const float v = in.out.getSample (c, i);
                if (! std::isfinite (v)) ++nonFinite;
                else peakOut = jmax (peakOut, std::abs (v));
            }
        say ("instance " + String (k + 1) + " check: non-finite samples " + String (nonFinite) + ", peak out "
             + String (Decibels::gainToDecibels (peakOut), 2) + " dBFS, latency now " + String (in.plug->getLatencySamples()));
        if (! writeWav (in.outPath, in.out, sr)) return 6;
    }

    if (editorTest)
    {
        if (auto* ed = insts[0]->plug->createEditorIfNeeded())
        {
            auto* win = new DocumentWindow ("editor test", Colours::black, 0);
            win->setUsingNativeTitleBar (true);
            win->setContentOwned (ed, true);
            win->setTopLeftPosition (-6000, -6000);
            win->setVisible (true);
            const double tEnd = Time::getMillisecondCounterHiRes() + 1500.0;
            int pos2 = 0;
            while (Time::getMillisecondCounterHiRes() < tEnd)
            {
                for (auto* in : insts)
                    run (*in, bufF, bufD, pos2, block);
                pos2 = (pos2 + block) % jmax (1, len - block);
                MessageManager::getInstance()->runDispatchLoopUntil (10);
            }
            say ("editor: opened " + String (ed->getWidth()) + "x" + String (ed->getHeight()) + ", ran 1.5 s with audio, closing");
            delete win;
            MessageManager::getInstance()->runDispatchLoopUntil (100);
            say ("editor: closed OK");
        }
        else say ("editor: createEditorIfNeeded returned null");
    }

    if (stateTest)
    {
        MemoryBlock mb;
        insts[0]->plug->getStateInformation (mb);
        auto inst2 = pfm.createPluginInstance (*types[0], sr, block, err);
        if (inst2 == nullptr) { say ("CREATE #2 FAILED: " + err); return 7; }
        inst2->setStateInformation (mb.getData(), (int) mb.getSize());
        int mism = 0;
        const auto& pa = insts[0]->plug->getParameters();
        const auto& pb = inst2->getParameters();
        for (int i = 0; i < jmin (pa.size(), pb.size()); ++i)
        {
            const String name = pa[i]->getName (100);
            if (name == "Masking Reference")    // a slot number: looked up by name on load, by design
                continue;
            if (std::abs (pa[i]->getValue() - pb[i]->getValue()) > 1e-6f)
            {
                ++mism;
                say ("  state mismatch: " + name + " " + pa[i]->getCurrentValueAsText() + " vs " + pb[i]->getCurrentValueAsText());
            }
        }
        say ("state round trip: " + String (pa.size()) + " params, " + String (mism) + " mismatches, " + String ((int) mb.getSize()) + " bytes");
    }

    if (thenIn.isNotEmpty())
    {
        auto& in = *insts[0];
        double sr2 = 0.0;
        if (! readWav (afm, thenIn, in.in, sr2)) return 2;
        if (in.in.getNumChannels() != in.nCh) { say ("--then file must have the same channel count"); return 2; }
        const int len2 = in.in.getNumSamples();
        in.out.setSize (in.nCh, len2);
        in.out.clear();
        in.nSc = 0;
        in.plug->releaseResources();
        setLayout (*in.plug, in.nCh, in.nSc);
        in.sc.setSize (jmax (1, in.nSc), len2);
        in.sc.clear();
        prepare (in, sr2);
        say ("then: latency " + String (in.plug->getLatencySamples()) + " samples @ " + String (sr2) + " Hz");
        for (int pos = 0; pos < len2;)
        {
            const int n = jmin (block, len2 - pos);
            run (in, bufF, bufD, pos, n);
            pos += n;
        }
        if (! writeWav (thenOut, in.out, sr2)) return 6;
    }

    for (auto* in : insts)
        in->plug->releaseResources();    // (writes the diagnostics file when --diag is given)
    MessageManager::getInstance()->runDispatchLoopUntil (50);
    while (insts.size() > 0)             // first created, first deleted
        insts.remove (0);
    return 0;
}
