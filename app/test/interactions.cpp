#include "core/Text.h"
#include "midi/MidiLearn.h"
#include "nodes/FxParameters.h"
#include "nodes/FxSettings.h"
#include "nodes/FxStatus.h"
#include "nodes/FxSummary.h"
#include "nodes/FxResponse.h"
#include "midi/MidiScope.h"
#include "project/ProjectStore.h"
#include "nodes/NodeManager.h"
#include "core/AppContext.h"
#include "nodes/DocSync.h"
#include "files/FileSyncService.h"
#include "cues/CueList.h"
#include "files/AudioConvert.h"
#include "audio/PreviewEngine.h"
#include "montage/Montage.h"
#include "audio/PitchRender.h"
#include "spatial/SpatialRender.h"
#include "stream/StreamSender.h"
#include "update/AppUpdater.h"
#include "update/UpdateLogic.h"
#include "stream_rx.h"
#include "mapa_osc.h"
#include "mapa_protocol.h"
#include <iostream>
#include <cstdlib>
static void require(bool result,const char* test){if(!result){std::cerr<<"FAIL: "<<test<<std::endl;std::exit(1);}}

// Faux oiseau UDP : envoie des hello, compte les /mapa/stop reçus (sans jamais les appliquer : STOP perdu).
struct FakeBird
{
    juce::DatagramSocket sock{false};
    int masterPort=0;
    explicit FakeBird(int port):masterPort(port){sock.bindToPort(0);}
    void hello(int state)
    {
        juce::uint8 out[512];
        const int k=mapa_osc_build(out,sizeof out,MAPA_OSC_HELLO,"ssssiiiihisiiiii","70:4b:ca:00:00:01","test","Rouge-gorge","#00d9ff",
                                   -50,4000,1000,state,(int64_t)0,1000,"a.wav",1,4096,MAPA_PROTOCOL_VERSION,MAPA_FX_PROTOCOL_VERSION,7);
        sock.write("127.0.0.1",masterPort,out,k);
    }
    int stopsWithin(int ms)
    {
        int stops=0;const auto end=juce::Time::getMillisecondCounter()+(juce::uint32)ms;
        while(juce::Time::getMillisecondCounter()<end)
        {
            if(sock.waitUntilReady(true,20)!=1)continue;
            juce::uint8 buf[1024];const int n=sock.read(buf,sizeof buf,false);
            mapa_osc_msg_t m;
            if(n>0&&mapa_osc_parse(buf,(size_t)n,&m)==0&&juce::String(m.address)==MAPA_OSC_STOP)++stops;
        }
        return stops;
    }
};

// STOP perdu en UDP : le maître le renvoie tant que l'oiseau annonce une lecture,
// sans couper une lecture lancée ensuite par KEY1 (secours local).
static void testStopReconciliation()
{
    NodeManager nm;int port=0;
    for(int p=39150;p<39190&&port==0;++p)if(nm.start(p))port=p;
    require(port!=0,"master test port available");
    FakeBird bird(port);
    bird.hello(MAPA_STATE_PLAYING);bird.stopsWithin(150);
    require(nm.snapshot().size()==1,"fake bird discovered");
    nm.stopAll(50,true);
    require(bird.stopsWithin(250)==1,"STOP sent once");
    bird.hello(MAPA_STATE_PLAYING);   // émis après la fin du fondu : l'oiseau n'a pas reçu l'arrêt
    require(bird.stopsWithin(150)==1,"STOP resent while the bird still plays");
    bool logged=false;for(const auto& l:nm.drainLog())logged|=l.contains("jouait encore");
    require(logged,"lost STOP reported in the log");
    bird.stopsWithin(150);
    bird.hello(MAPA_STATE_IDLE);       // 300 ms après le renvoi : arrêt confirmé
    require(bird.stopsWithin(250)==0,"no STOP once the bird reports idle");
    bird.hello(MAPA_STATE_PLAYING);   // lecture locale par KEY1 après l'arrêt confirmé
    require(bird.stopsWithin(250)==0,"local KEY1 playback is left alone");
    nm.playAll(300);bird.stopsWithin(100);nm.stopAll(50,true);bird.stopsWithin(250);
    bird.hello(MAPA_STATE_ARMED);     // PLAY reçu mais STOP perdu : armé
    require(bird.stopsWithin(150)==1,"STOP resent to an armed bird");
    nm.stop();
    std::cout<<"Transport: lost STOP resent until the bird reports idle, KEY1 local playback preserved"<<std::endl;
}

// Étagement des gains (26/11/2026) : crête saturée signalée, master plafonné à 0 dB, ampli HP au choix de l'utilisateur.
static void testGainStaging()
{
    NodeManager nm;int port=0;
    for(int p=39260;p<39300&&port==0;++p)if(nm.start(p))port=p;
    require(port!=0,"gain staging: master test port available");
    FakeBird bird(port);
    bird.hello(MAPA_STATE_IDLE);bird.stopsWithin(150);
    require(nm.snapshot().size()==1,"gain staging: fake bird discovered");
    const auto mac=nm.snapshot()[0].mac;
    auto meter=[&](float peak){juce::uint8 out[64];const int k=mapa_osc_build(out,sizeof out,MAPA_OSC_METER,"ff",0.1,(double)peak);
        bird.sock.write("127.0.0.1",port,out,k);juce::Thread::sleep(60);};
    meter(0.9f);
    require(!nm.snapshot()[0].clipping(juce::Time::getMillisecondCounterHiRes()),"gain staging: a peak below 0 dBFS is not clipping");
    meter(1.4f);meter(1.6f);
    const auto n=nm.snapshot()[0];
    require(n.clipping(juce::Time::getMillisecondCounterHiRes())&&std::abs(n.clipPeak-1.6f)<1e-4f,"gain staging: clipping held with its worst peak");
    int warnings=0;for(const auto& l:nm.drainLog())warnings+=l.contains("Saturation")?1:0;
    require(warnings==1,"gain staging: one log line per clipping episode");
    nm.setMasterDb(6.0f);
    require(nm.getMasterDb()==0.0f,"gain staging: master capped at 0 dB");
    // /mapa/audio/out : pa envoyé tel que choisi, y compris en jack seul
    auto audioOut=[&](int& pa,int& route){const auto end=juce::Time::getMillisecondCounter()+300;
        while(juce::Time::getMillisecondCounter()<end){if(bird.sock.waitUntilReady(true,20)!=1)continue;
            juce::uint8 buf[1024];const int r=bird.sock.read(buf,sizeof buf,false);mapa_osc_msg_t m;
            if(r>0&&mapa_osc_parse(buf,(size_t)r,&m)==0&&juce::String(m.address)==MAPA_OSC_AUDIO_OUT)
            {pa=mapa_osc_get_i32(&m,0,-1);route=mapa_osc_get_i32(&m,1,-1);return true;}}return false;};
    int pa=-1,route=-1;
    nm.setAudioOut(mac,true,1,-6);
    require(audioOut(pa,route)&&pa==1&&route==1,"gain staging: amplifier left on with the jack only when the user wants it");
    nm.setAudioOut(mac,false,1,-6);
    require(audioOut(pa,route)&&pa==0&&route==1,"gain staging: amplifier off on request");
    nm.stop();
    std::cout<<"Gain staging: clipping reported once and held 3 s, master capped at 0 dB, amplifier under user control"<<std::endl;
}

// Transport v2 face au simulateur Python (tools/test_app_transport.py) : la sonde écoute,
// annonce son port, attend deux oiseaux v2 puis joue lecture / pause / déplacement / arrêt.
// les répétitions du transport passent par un juce::Timer : la boucle de messages doit tourner
static void pump(int ms){juce::MessageManager::getInstance()->runDispatchLoopUntil(ms);}

// Mise à jour intégrée, partie sans réseau : versions, choix de la release, ordre des assets.
static void testUpdateLogic()
{
    int v[3];
    require(UpdateLogic::parseVersion("0.3.12",v)&&v[0]==0&&v[1]==3&&v[2]==12,"version x.y.z parsed");
    for(const char* bad:{"0.3","v0.3.1","0.3.1-beta","0..1","a.b.c","1.2.3.4",""," "})
        require(!UpdateLogic::parseVersion(bad,v),"malformed versions rejected");
    require(UpdateLogic::isNewer("0.3.10","0.3.9"),"numeric, not lexical, comparison");
    require(UpdateLogic::isNewer("1.0.0","0.9.99"),"major wins");
    require(!UpdateLogic::isNewer("0.3.9","0.3.9"),"same version is not newer");
    require(!UpdateLogic::isNewer("0.3.8","0.3.9"),"older is not newer");
    require(!UpdateLogic::isNewer("garbage","0.3.9")&&!UpdateLogic::isNewer("0.4.0",""),"unreadable never newer");
    require(UpdateLogic::leadingVersion("0.3.1 · Nov 26")=="0.3.1"&&UpdateLogic::leadingVersion("mapa_node 0.2.5")=="0.2.5","firmware version extracted");
    require(UpdateLogic::leadingVersion("?").isEmpty(),"no firmware version");
    const auto releases=juce::JSON::parse(R"([
        {"tag_name":"v0.4.0-beta.1","draft":true,"assets":[{"name":"latest-macos.json","browser_download_url":"draft"}]},
        {"tag_name":"v0.3.0-beta.1","assets":[{"name":"latest-macos.json","browser_download_url":"m03"},{"name":"MAPA-0.3.0-beta-macOS-arm64.zip","browser_download_url":"z03"}]},
        {"tag_name":"v0.10.0-beta.1","assets":[{"name":"MAPA-0.10.0-beta-macOS-arm64.zip","browser_download_url":"z10"}]},
        {"tag_name":"v0.2.0-beta.1","assets":[{"name":"latest-macos.json","browser_download_url":"m02"}]},
        {"tag_name":"nightly","assets":[{"name":"latest-macos.json","browser_download_url":"n"}]}])");
    const auto r=UpdateLogic::pickRelease(releases);
    require(r.found()&&r.manifestUrl=="m03"&&r.tag=="v0.3.0-beta.1","highest tag with a manifest, drafts skipped");
    require(UpdateLogic::assetUrl(r.assets,"MAPA-0.3.0-beta-macOS-arm64.zip")=="z03","zip resolved in the same release");
    require(!UpdateLogic::pickRelease(juce::JSON::parse("{}")).found(),"non-array answer");
    require(!UpdateLogic::canSelfInstall(juce::File("/private/var/folders/x/AppTranslocation/ABC/d/MAPA Master.app")),"translocated app refused");
    require(!UpdateLogic::canSelfInstall(juce::File("/usr/bin/true")),"non-bundle refused");
}

// Mise à jour de bout en bout contre un faux GitHub local (tools/test_app_updater.py) :
// --updater VERSION_COURANTE APP_CIBLE DOSSIER_TRAVAIL ATTENDU (available|uptodate|failed) [install]
static int updaterProbe(int argc,char** argv)
{
    if(argc<6)return 2;
    auto* up=AppUpdater::getInstance();
    up->setForTesting(argv[2],juce::File(argv[3]),juce::File(argv[4]));
    const juce::String expect(argv[5]);
    const bool install=argc>6&&juce::String(argv[6])=="install";
    auto waitFor=[up](std::initializer_list<AppUpdater::State> done,int ms){
        const auto end=juce::Time::getMillisecondCounter()+(juce::uint32)ms;
        while(juce::Time::getMillisecondCounter()<end){
            const auto s=up->state();
            for(auto d:done)if(s==d)return true;
            juce::Thread::sleep(20);
        }
        return false;
    };
    up->check();
    using S=AppUpdater::State;
    if(!waitFor({S::updateAvailable,S::upToDate,S::failed},20000)){std::cout<<"TIMEOUT check"<<std::endl;return 1;}
    const auto s=up->state();
    std::cout<<"STATE "<<(s==S::updateAvailable?"available":s==S::upToDate?"uptodate":"failed")<<" "<<up->latestVersion()<<" "<<up->errorMessage()<<std::endl;
    if((expect=="available")!=(s==S::updateAvailable)||(expect=="uptodate")!=(s==S::upToDate)||(expect=="failed")!=(s==S::failed))return 1;
    if(!install)return 0;
    up->downloadAndInstall();
    if(!waitFor({S::readyToRestart,S::failed},60000)){std::cout<<"TIMEOUT install"<<std::endl;return 1;}
    std::cout<<"INSTALL "<<(up->state()==S::readyToRestart?"ok":"failed")<<" "<<up->errorMessage()<<" "<<up->progressText()<<std::endl;
    return up->state()==S::readyToRestart?0:1;
}

static int transportV2Probe()
{
    NodeManager nm;int port=0;
    for(int p=39200;p<39260&&port==0;++p)if(nm.start(p))port=p;
    std::cout<<"PORT "<<port<<std::endl;
    auto waitFor=[&](auto cond,double seconds){const auto end=juce::Time::getMillisecondCounterHiRes()+seconds*1000;
        while(juce::Time::getMillisecondCounterHiRes()<end){if(cond())return true;pump(20);}return cond();};
    auto birds=[&]{std::vector<NodeInfo> v;for(auto&n:nm.snapshot())if(n.isV2()&&n.voicesMs>0)v.push_back(n);return v;};
    if(!waitFor([&]{return birds().size()==2;},8)){std::cerr<<"FAIL: two v2 birds online"<<std::endl;return 1;}
    auto acked=[&]{const auto rev=nm.transport().rev;for(auto&n:birds())if(n.transportAck!=rev)return false;return true;};
    nm.transportPlay(200);
    if(!waitFor(acked,3)){std::cerr<<"FAIL: PLAY acknowledged despite losses"<<std::endl;return 1;}
    pump(600);
    nm.transportPause(10);
    if(!waitFor(acked,3)){std::cerr<<"FAIL: PAUSE acknowledged"<<std::endl;return 1;}
    pump(300);
    const auto at=nm.piecePositionUs();
    for(auto&n:birds())if(std::llabs(n.piecePosUs-at)>30000){std::cerr<<"FAIL: birds frozen where the master paused ("
        <<n.piecePosUs<<" vs "<<at<<")"<<std::endl;return 1;}
    nm.transportSeek(5000000);
    if(!waitFor(acked,3)){std::cerr<<"FAIL: seek acknowledged"<<std::endl;return 1;}
    pump(300);
    for(auto&n:birds())if(n.piecePosUs!=5000000){std::cerr<<"FAIL: seek while paused"<<std::endl;return 1;}
    nm.transportPlay(150);
    if(!waitFor(acked,3)){std::cerr<<"FAIL: resume acknowledged"<<std::endl;return 1;}
    pump(500);
    for(auto&n:birds())if(n.piecePosUs<5000000){std::cerr<<"FAIL: resume from the seek position"<<std::endl;return 1;}
    nm.transportStop(50);
    if(!waitFor(acked,3)){std::cerr<<"FAIL: STOP acknowledged"<<std::endl;return 1;}
    pump(300);
    for(auto&n:birds())if(n.piecePosUs!=0){std::cerr<<"FAIL: STOP returns to the start"<<std::endl;return 1;}

    // fichiers requis (lecteurs) envoyés au faux oiseau, puis export de carte SD
    {
        const auto dir=juce::File::createTempFile("mapa-sync");dir.createDirectory();
        juce::Array<juce::File> wavs;
        for(auto name:{"pad_a.wav","pad_b.wav","extra.wav"})
        {
            const auto f=dir.getChildFile(name);
            std::unique_ptr<juce::OutputStream> os=std::make_unique<juce::FileOutputStream>(f);
            juce::WavAudioFormat wavFmt;
            auto w=wavFmt.createWriterFor(os,juce::AudioFormatWriterOptions{}.withSampleRate(48000).withNumChannels(1).withBitsPerSample(16));
            juce::AudioBuffer<float> b(1,4800);b.clear();w->writeFromAudioSampleBuffer(b,0,4800);
            w.reset();wavs.add(f);
        }
        FileSyncService fs(nm);
        if(!fs.addFiles(wavs).isEmpty()){std::cerr<<"FAIL: sync library"<<std::endl;return 1;}
        const auto target=birds()[1].mac;
        PlayerSlot a;a.file="pad_a.wav";PlayerSlot b;b.file="pad_b.wav";
        nm.setPlayerSlot(target,0,a);nm.setPlayerSlot(target,1,b);
        // transferts au repos seulement (R5) : attendre que le hello de l'oiseau dise « repos » après l'arrêt
        waitFor([&]{for(auto&n:birds())if(n.mac==target)return n.state==MAPA_STATE_IDLE;return false;},8);
        if(!fs.syncNode(target)){std::cerr<<"FAIL: sync launched"<<std::endl;return 1;}
        if(!waitFor([&]{return fs.transfer(target).state==FileSyncService::TransferState::Done;},15))
            {std::cerr<<"FAIL: library files sent ("<<fs.transfer(target).message<<")"<<std::endl;return 1;}
        if(!waitFor([&]{for(auto&n:birds())if(n.mac==target)return fs.listing(target).ok&&fs.missingOn(n).isEmpty();return false;},8))
            {std::cerr<<"FAIL: nothing missing on the bird after sync"<<std::endl;return 1;}
        // 26/11/2026 : toute la bibliothèque de la session va sur la SD, même un fichier qu'aucun lecteur n'utilise
        if(!waitFor([&]{const auto sd=fs.sdSummary(target);return sd.known&&sd.total==3&&sd.present==3&&sd.missingBytes==0;},8)
           ||fs.listing(target).files.count("extra.wav")==0)
            {std::cerr<<"FAIL: whole library on the bird's SD"<<std::endl;return 1;}
        const auto card=dir.getChildFile("carte");card.createDirectory();
        fs.scoreJson=[](const juce::String&){return DocSync::emptyScore();};
        if(!fs.exportCard(target,card)||!waitFor([&]{return fs.transfer(target).state==FileSyncService::TransferState::Done;},10))
            {std::cerr<<"FAIL: SD card export"<<std::endl;return 1;}
        if(!card.getChildFile("pad_a.wav").existsAsFile()||!card.getChildFile("pad_b.wav").existsAsFile()||!card.getChildFile("extra.wav").existsAsFile()
           ||!card.getChildFile("mapa/players.json").loadFileAsString().contains("pad_b.wav")
           ||!card.getChildFile("mapa/score.json").existsAsFile())
            {std::cerr<<"FAIL: SD card content"<<std::endl;return 1;}
        nm.setPlayers(target,{});
        dir.deleteRecursively();
    }

    // lecteurs et partition par DocSync, puis pad et point d'arrêt
    DocSync docs(nm);
    const juce::String score="{\"format\":\"mapa-score\",\"version\":1,\"voices_reserved\":1,"
        "\"clips\":[{\"id\":1,\"file\":\"nappe.wav\",\"at_us\":0}],\"holds\":[{\"at_us\":400000}]}";
    docs.scoreFor=[score](const juce::String&){return score;};
    const auto mac=birds()[0].mac;
    PlayerSlot pad;pad.file="appel.wav";pad.mode=PlayerSlot::Toggle;
    nm.setPlayerSlot(mac,0,pad);
    docs.refreshNow();
    if(!waitFor([&]{for(auto&n:birds())if(!docs.upToDate(n.mac))return false;return true;},8))
        {std::cerr<<"FAIL: players and score pushed to every bird"<<std::endl;return 1;}
    nm.triggerPlayer(mac,0,MAPA_ACT_PRESS,1.0f);
    auto padState=[&]{for(auto&n:birds())if(n.mac==mac)return n.playerState[0];return -1;};
    if(!waitFor([&]{return padState()==2;},3)){std::cerr<<"FAIL: pad playing"<<std::endl;return 1;}
    nm.triggerPlayer(mac,0,MAPA_ACT_PRESS,1.0f);
    if(!waitFor([&]{return padState()==0;},3)){std::cerr<<"FAIL: toggle pad stops"<<std::endl;return 1;}
    nm.transportPlay(100);
    if(!waitFor([&]{return nm.heldAt()==0&&nm.transport().state==NodeManager::Transport::Pause;},4))
        {std::cerr<<"FAIL: hold point reached, master waits for GO"<<std::endl;return 1;}
    if(std::llabs(nm.piecePositionUs()-400000)>20000){std::cerr<<"FAIL: held at 0.4 s"<<std::endl;return 1;}
    nm.transportPlay(100); // GO
    if(!waitFor([&]{for(auto&n:birds())if(n.piecePosUs<=420000)return false;return true;},3))
        {std::cerr<<"FAIL: GO resumes after the hold"<<std::endl;return 1;}
    nm.transportStop(50);
    nm.stop();
    std::cout<<"Transport v2: play, pause, seek, resume, stop acknowledged despite 30 % losses; required files synced and SD card exported; players and score pushed; pad toggled; hold point and GO"<<std::endl;
    return 0;
}

// Boucle de répétition : raccord programmé à la date exacte de la fin, position continue jusque-là.
static void testRehearsalLoop()
{
    NodeManager nm;
    nm.transportSeek(9000000);
    nm.transportPlay(100);
    const auto t=nm.transport();
    require(nm.transportLoop(9400000,8000000,50),"loop jump scheduled ahead");
    const auto u=nm.transport();
    require(u.rev!=t.rev&&u.state==NodeManager::Transport::Play&&u.posUs==8000000&&u.tMaster==t.tMaster+400000,
            "loop jump dated exactly at the loop end");
    require(nm.piecePositionUs()==9000000,"position follows the old playback until the jump");
    require(nm.transportLoop(9400000,8000000,50)&&nm.transport().rev==u.rev,"already scheduled: no new revision");
    nm.transportSeek(9300000,100);
    require(nm.piecePositionUs()==9300000,"a seek cancels the scheduled jump");
    require(!nm.transportLoop(9350000,8000000,300),"jump too close to now is refused");
    nm.transportPause();
    require(!nm.transportLoop(9400000,8000000,50),"no loop jump while paused");
    AppContext::RehearsalLoop l;l.setRange(5000000,2000000);
    require(l.startUs==2000000&&l.endUs==5000000&&l.hasRange(),"range dragged to the left is sorted");
    std::cout<<"Rehearsal loop: jump dated at the loop end, position continuous, seek cancels, refused when too close or paused"<<std::endl;
}

// Import : un AIFF 44,1 kHz devient un WAV 48 kHz 24 bits, même durée, même hauteur.
static void testConversion()
{
    juce::AudioFormatManager fm;fm.registerBasicFormats();
    const auto dir=juce::File::createTempFile("mapa-convert");dir.createDirectory();
    const auto src=dir.getChildFile("la440.aiff"),dst=dir.getChildFile("la440.wav");
    {
        std::unique_ptr<juce::OutputStream> os=std::make_unique<juce::FileOutputStream>(src);
        juce::AiffAudioFormat aiff;
        auto w=aiff.createWriterFor(os,juce::AudioFormatWriterOptions{}.withSampleRate(44100).withNumChannels(1).withBitsPerSample(16));
        require(w!=nullptr,"test AIFF writer");
        juce::AudioBuffer<float> b(1,44100);
        for(int i=0;i<44100;++i)b.setSample(0,i,0.5f*std::sin(2.0*juce::MathConstants<double>::pi*440.0*i/44100.0));
        w->writeFromAudioSampleBuffer(b,0,44100);
    }
    const auto in=AudioConvert::probe(fm,src);
    require(in&&!AudioConvert::birdReady(*in,src),"AIFF 44.1 kHz needs conversion");
    require(AudioConvert::convert(fm,src,dst).isEmpty(),"conversion succeeds");
    const auto out=AudioConvert::probe(fm,dst);
    require(out&&AudioConvert::birdReady(*out,dst)&&out->bits==24&&out->sampleRate==48000.0,"converted to WAV 48 kHz 24 bits");
    if(std::llabs(out->frames-48000)>4)std::cerr<<"frames="<<out->frames<<std::endl;
    require(std::llabs(out->frames-48000)<=4,"duration preserved (1 s)");
    std::unique_ptr<juce::AudioFormatReader> r{fm.createReaderFor(dst)};
    juce::AudioBuffer<float> b(1,48000);r->read(&b,0,48000,0,true,false);
    int crossings=0;for(int i=1000;i<47000;++i)if(b.getSample(0,i-1)<0&&b.getSample(0,i)>=0)++crossings;
    if(std::abs(crossings-422)>2)std::cerr<<"crossings="<<crossings<<std::endl;
    require(std::abs(crossings-422)<=2,"pitch preserved (440 Hz : 46000 samples at 48 kHz = 422 cycles)");
    dir.deleteRecursively();
    std::cout<<"Import: AIFF 44.1 kHz converted to WAV 48 kHz 24 bits, duration and pitch preserved"<<std::endl;
}

// Pré-écoute : le moteur de l'oiseau tourne dans l'app sur la bibliothèque (pad et partition).
static void testPreview()
{
    const auto dir=juce::File::createTempFile("mapa-preview");dir.createDirectory();
    const auto wavFile=dir.getChildFile("const.wav");
    {
        std::unique_ptr<juce::OutputStream> os=std::make_unique<juce::FileOutputStream>(wavFile);
        juce::WavAudioFormat wavFmt;
        auto w=wavFmt.createWriterFor(os,juce::AudioFormatWriterOptions{}.withSampleRate(48000).withNumChannels(1).withBitsPerSample(16));
        juce::AudioBuffer<float> b(1,48000);for(int i=0;i<48000;++i)b.setSample(0,i,0.25f);
        w->writeFromAudioSampleBuffer(b,0,48000);
    }
    NodeManager nm;FileSyncService files(nm);
    require(files.addFiles(juce::Array<juce::File>{wavFile}).isEmpty(),"preview library");
    PreviewEngine pe(files);
    PlayerBank bank;bank[0].file="const.wav";bank[0].gainDb=-6.0206f;
    pe.setPlayers("bird",bank);
    std::vector<float> out(2*4800);
    pe.renderForTest(out.data(),240); // applique les lecteurs
    pe.trigger("bird",0,MAPA_ACT_PRESS);
    pe.renderForTest(out.data(),240); // le déclenchement demande le fichier
    pe.fillForTest();
    pe.renderForTest(out.data(),4800);
    require(std::abs(out[2*1000]-0.125f)<2e-3f&&std::abs(out[2*1000+1]-0.125f)<2e-3f,"pad heard at its gain (mono on both channels)");
    // partition : un clip à 0,1 s, lecture depuis le début
    pe.trigger("bird",0,MAPA_ACT_STOP);pe.renderForTest(out.data(),2400);
    pb_clip_t clip{};clip.id=1;std::snprintf(clip.file,PB_NAME,"const.wav");clip.at_us=100000;clip.len=9600;clip.speed=1;clip.gain=1;clip.matrix=-1;
    pe.setScore("bird",{clip},{},1);
    pe.renderForTest(out.data(),240);
    pe.transport(MAPA_TRANSPORT_PLAY,0);
    pe.renderForTest(out.data(),240);
    pe.fillForTest();
    std::vector<float> piece(2*9600);
    pe.renderForTest(piece.data(),9600);
    int first=-1;for(int i=0;i<9600;++i)if(piece[(size_t)(2*i)]!=0.0f){first=i;break;}
    require(first>=4300&&first<=4900,"score clip starts at 0.1 s in the preview");
    require(std::abs(piece[2*8000]-0.25f)<2e-3f,"score clip at full gain");
    // séquence : le Mac exécute le même programme que l'oiseau (répéter 2 fois : jouer, attendre 50 ms)
    {
        PlayerBank sb;
        sb[3].sequence=juce::JSON::parse("{\"seed\":1,\"steps\":[{\"op\":\"repeat\",\"count\":2,\"body\":["
                                         "{\"op\":\"play\",\"file\":\"const.wav\"},{\"op\":\"wait\",\"ms\":50}]}]}");
        require(sb[3].isSequence()&&sb[3].sequenceFiles().contains("const.wav"),"sequence slot and its files");
        pe.setPlayers("seq",sb);
        pe.setSolo("seq"); // n'écouter que cet oiseau (la partition du test précédent tourne encore)
        pe.renderForTest(out.data(),240);
        pe.trigger("seq",3,MAPA_ACT_PRESS);
        std::vector<float> all;
        for(int k=0;k<12;++k){pe.fillForTest();std::vector<float> b(2*9600);pe.renderForTest(b.data(),9600);all.insert(all.end(),b.begin(),b.end());}
        int onsets=0;for(size_t i=2;i<all.size();i+=2)if(all[i]!=0.0f&&all[i-2]==0.0f)++onsets;
        require(onsets==2,"sequence plays twice in the preview");
    }
    dir.deleteRecursively();
    std::cout<<"Preview: bird engine on the Mac, pad, score clip and sequence rendered from the library"<<std::endl;
}

// Rôle prévu associé à une carte, puis carte remplacée : réglages, lecteurs, cues et MIDI suivent le rôle.
static void testRoles()
{
    NodeManager nm;CueList cues(nm);MidiLearn midi(false);
    NodeInfo card;card.mac="70:4b:ca:00:00:aa";card.name="carte neuve";card.gainDb=0;nm.addKnownNode(card);
    const auto role=nm.addVirtualRole("Rouge-gorge");
    require(role.startsWith("role-")&&nm.snapshot().size()==2,"virtual role created");
    PlayerSlot p;p.file="appel.wav";nm.setPlayerSlot(role,2,p);nm.setGainDb(role,-12);
    const int cue=cues.addFromCurrentState(-1);require(cue>=0,"cue with the role level");
    midi.assignCC({MidiLearn::Target::NodeGain,role},1,7);
    require(nm.assignCard(role,card.mac),"role takes the card");
    cues.rekey(role,card.mac);midi.rekey(role,card.mac);
    const auto snap=nm.snapshot();
    require(snap.size()==1&&snap[0].mac==card.mac&&snap[0].name=="Rouge-gorge"&&snap[0].gainDb==-12.0f,"role settings kept, card entry merged");
    require(snap[0].players[2].file=="appel.wav","players kept");
    require(cues.levelsSummary(cue).isNotEmpty()&&cues.cues()[(size_t)cue].levels.count(card.mac)==1,"cue levels follow the role");
    require(midi.describe({MidiLearn::Target::NodeGain,card.mac})=="CC7 ch1","MIDI mapping follows the role");
    // carte en panne remplacée par une autre
    NodeInfo spare;spare.mac="70:4b:ca:00:00:bb";nm.addKnownNode(spare);
    require(nm.assignCard(card.mac,spare.mac)&&nm.snapshot().size()==1&&nm.snapshot()[0].mac==spare.mac
            &&nm.snapshot()[0].name=="Rouge-gorge","broken card replaced");
    require(!nm.assignCard(spare.mac,"role-absent"),"cannot assign a virtual key as a card");
    std::cout<<"Roles: planned bird associated with a card, card replaced, cues and MIDI follow"<<std::endl;
}

// Montage : compilation par oiseau, pic de voix avec la préparation, découpe, annulation, session.
static void testMontage()
{
    Montage m;
    auto clip=[](uint32_t id,const char* f,juce::int64 startUs,double seconds){MontageClip c;c.id=id;c.file=f;c.startUs=startUs;c.len=(juce::int64)(seconds*48000);return c;};
    m.edit("pose",[&](Montage::State& s){
        MontageTrack t;t.role="aa";t.name="Nappes";
        t.clips.push_back(clip(1,"nappe_a.wav",0,10.0));
        t.clips.push_back(clip(2,"nappe_b.wav",9000000,10.0)); // fondu enchaîné d'1 s sur la même piste
        s.tracks.push_back(t);
        MontageTrack u;u.role="bb";u.name="Chants";u.clips.push_back(clip(3,"merle.wav",2000000,1.0));s.tracks.push_back(u);
        s.holds.push_back({5000000,"attente"});s.nextId=4;});
    auto a=m.compiledFor("aa");
    require(a.peak==2&&a.overflowAtUs<0,"crossfade on one track needs two voices");
    require(a.files.size()==2&&a.files.contains("nappe_b.wav")&&m.filesFor("bb")[0]=="merle.wav","required files per bird");
    const auto doc=juce::JSON::parse(a.json);
    require(doc.getProperty("format","").toString()=="mapa-score"&&(int)doc.getProperty("voices_reserved",0)==2
            &&doc.getProperty("clips",{}).size()==2&&doc.getProperty("holds",{}).size()==1,"bird score JSON");
    require(m.compiledFor("cc").json.isEmpty(),"no clip, no score");
    // deux clips enchaînés bord à bord : la préparation du second chevauche le premier
    m.edit("enchaîne"_u8,[&](Montage::State& s){s.tracks[1].clips.push_back(clip(4,"merle2.wav",3000000,1.0));s.nextId=5;});
    require(m.compiledFor("bb").peak==2,"back-to-back clips overlap during preparation");
    // cinq sons ensemble (budget : 4 voix) : refus daté
    require(!m.edit("trop",[&](Montage::State& s){for(uint32_t k=0;k<5;++k)s.tracks[1].clips.push_back(clip(10+k,"x.wav",20000000,2.0));s.nextId=20;}),
            "edit over budget refused");
    require(m.lastRefusal().contains("0:20")&&m.compiledFor("bb").overflowAtUs<0,"refusal dated, montage unchanged");
    {Montage::State s=m.state();for(uint32_t k=0;k<5;++k)s.tracks[1].clips.push_back(clip(10+k,"x.wav",20000000,2.0));
     require(Montage::compileRole(s,"bb").overflowAtUs==20000000,"over budget at 20 s");}
    m.undo().undo();
    require(m.compiledFor("bb").peak==1,"undo the back-to-back clip");
    m.undo().redo();m.undo().undo();
    // découpe
    m.edit("coupe",[&](Montage::State& s){require(Montage::split(s,1,4000000)!=0,"split inside the clip");});
    const auto st=m.state();
    const MontageClip* first=nullptr;const MontageClip* second=nullptr;
    for(auto& c:st.tracks[0].clips){if(c.id==1)first=&c;if(c.startUs==4000000)second=&c;}
    require(first&&second&&first->len==4*48000&&second->in==4*48000&&second->len==6*48000,"split keeps the content continuous");
    // session et changement de clé
    Montage copy;copy.fromVar(juce::JSON::parse(juce::JSON::toString(m.toVar())));
    require(copy.state().tracks.size()==2&&copy.compiledFor("aa").json==m.compiledFor("aa").json,"montage survives the session");
    copy.rekey("aa","70:4b:ca:00:00:01");
    require(copy.compiledFor("70:4b:ca:00:00:01").peak==2&&copy.compiledFor("aa").json.isEmpty(),"montage follows the card");
    std::cout<<"Montage: per-bird scores, voice peak with preparation, overflow dated, split, undo, session, rekey"<<std::endl;
}

// Hauteur indépendante : la4 (440 Hz, 1 s) -> tempo 0,5 et +12 demi-tons : 2 s à 880 Hz.
static void testPitchRender()
{
    if(!PitchRender::available()){std::cout<<"Pitch render: Rubber Band absent, skipped"<<std::endl;return;}
    const auto dir=juce::File::createTempFile("mapa-pitch");dir.createDirectory();
    const auto src=dir.getChildFile("la.wav"),dst=dir.getChildFile(PitchRender::derivedName("la.wav",0.5,12));
    {
        std::unique_ptr<juce::OutputStream> os=std::make_unique<juce::FileOutputStream>(src);
        juce::WavAudioFormat wavFmt;
        auto w=wavFmt.createWriterFor(os,juce::AudioFormatWriterOptions{}.withSampleRate(48000).withNumChannels(1).withBitsPerSample(24));
        juce::AudioBuffer<float> b(1,48000);
        for(int i=0;i<48000;++i)b.setSample(0,i,0.5f*std::sin(2.0*juce::MathConstants<double>::pi*440.0*i/48000.0));
        w->writeFromAudioSampleBuffer(b,0,48000);
    }
    require(PitchRender::render(src,dst,0.5,12.0).isEmpty(),"pitch render succeeds");
    require(dst.getFileName()=="la_t0.50_p+12.0.wav","derived file name");
    juce::AudioFormatManager fm;fm.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> r{fm.createReaderFor(dst)};
    require(r!=nullptr&&std::llabs(r->lengthInSamples-96000)<=2400,"tempo 0.5 doubles the duration");
    juce::AudioBuffer<float> b(1,(int)r->lengthInSamples);r->read(&b,0,(int)r->lengthInSamples,0,true,false);
    int crossings=0;for(int i=24000;i<72000;++i)if(b.getSample(0,i-1)<0&&b.getSample(0,i)>=0)++crossings;
    require(std::abs(crossings-880)<=12,"pitch one octave up (880 Hz over 1 s)");
    dir.deleteRecursively();
    std::cout<<"Pitch render: Rubber Band offline, duration doubled and pitch up one octave"<<std::endl;
}

// DBAP et rendu par oiseau (voie A) : une source traverse de A vers B.
static void testSpatial()
{
    const std::vector<juce::Point<float>> two{{0,0},{10,0}};
    auto g=Dbap::gains({5,0},two,6.0f,0.5f);
    require(std::abs(g[0]-g[1])<1e-6f&&std::abs(g[0]*g[0]+g[1]*g[1]-1.0f)<1e-5f,"DBAP: midway is symmetric, power normalised");
    g=Dbap::gains({1,0},two,6.0f,0.5f);
    require(g[0]>g[1]*3&&std::abs(g[0]*g[0]+g[1]*g[1]-1.0f)<1e-5f,"DBAP: the nearest bird dominates");
    const std::vector<juce::Point<float>> four{{0,0},{10,0},{0,10},{10,10}};
    float sum=0;for(float x:Dbap::gains({3,7},four,6.0f,0.5f))sum+=x*x;
    require(std::abs(sum-1.0f)<1e-5f,"DBAP: power normalised with four birds");
    SpatialSource s;s.name="voix";s.path={{0,0,0},{1000000,10,0}};
    require(s.positionAt(500000).x==5.0f&&s.positionAt(2000000).x==10.0f,"trajectory interpolation and hold");
    SpatialScene scene;scene.add("a",SpatialSource::Matrix).path={{0,1,2}};
    SpatialScene copy;copy.fromVar(juce::JSON::parse(juce::JSON::toString(scene.toVar())));
    require(copy.sources.size()==1&&copy.sources[0].mode==SpatialSource::Matrix&&copy.sources[0].path.size()==1,"scene survives the session");
    // rendu : constante 0,5 pendant 1 s, de A (0,0) vers B (10,0)
    const auto dir=juce::File::createTempFile("mapa-spat");dir.createDirectory();
    const auto src=dir.getChildFile("voix.wav");
    {
        std::unique_ptr<juce::OutputStream> os=std::make_unique<juce::FileOutputStream>(src);
        juce::WavAudioFormat wavFmt;
        auto w=wavFmt.createWriterFor(os,juce::AudioFormatWriterOptions{}.withSampleRate(48000).withNumChannels(2).withBitsPerSample(24));
        juce::AudioBuffer<float> b(2,48000);for(int c=0;c<2;++c)for(int i=0;i<48000;++i)b.setSample(c,i,0.5f);
        w->writeFromAudioSampleBuffer(b,0,48000);
    }
    const auto res=SpatialRender::render(s,src,{{"aa","Merle",{0,0}},{"bb","Pinson",{10,0}}},dir.getChildFile("rendu"));
    require(res.error.isEmpty()&&res.files.size()==2&&res.frames==48000,"render one file per bird");
    juce::AudioFormatManager fm;fm.registerBasicFormats();
    auto read=[&](const juce::File& f){std::unique_ptr<juce::AudioFormatReader> r{fm.createReaderFor(f)};juce::AudioBuffer<float> b(1,48000);r->read(&b,0,48000,0,true,false);return b;};
    const auto a=read(res.files[0].second),b=read(res.files[1].second);
    require(a.getSample(0,100)>0.4f&&b.getSample(0,100)<0.15f,"start: on A");
    require(a.getSample(0,47900)<0.15f&&b.getSample(0,47900)>0.4f,"end: on B");
    for(int i:{100,12000,24000,36000,47900}){const float e=a.getSample(0,i)*a.getSample(0,i)+b.getSample(0,i)*b.getSample(0,i);
        require(std::abs(e-0.25f)<0.01f,"constant energy along the path");}
    require(res.files[0].second.getFileName()=="spat_voix_Merle.wav","rendered file name");
    dir.deleteRecursively();
    std::cout<<"Spatial: DBAP normalised, trajectory, per-bird render A to B at constant energy"<<std::endl;
}

// Voie C : le Mac diffuse une entrée en direct ; un « oiseau » (stream_rx du firmware) la rejoue à la date maître.
static double tonePower(const std::vector<float>& x,size_t from,double hz)
{
    // fenêtre de 0,5 s : une dérive de 300 ppm décale 440 Hz de 0,13 Hz, sans effet sur 0,5 s
    double re=0,im=0;const size_t end=std::min(x.size(),from+24000);for(size_t i=from;i<end;++i){const double ph=2.0*juce::MathConstants<double>::pi*hz*(double)(i-from)/48000.0;re+=x[i]*std::cos(ph);im+=x[i]*std::sin(ph);}
    const double n=(double)(end-from);return (re*re+im*im)/(n*n);
}
struct StreamRun
{
    std::vector<float> outA,outB;std::vector<juce::int64> indexA;std::vector<juce::uint32> seqA;
    juce::int64 firstT=0;StreamSender::Stats st;juce::uint32 resyncs=0,concealed=0;
};
static StreamRun runStream(double deviceRate,double devicePpm,int seconds,juce::int64 stallAtUs=-1)
{
    StreamRun res;
    StreamSender tx;
    double now=1000000.0;
    tx.clock=[&]{return (juce::int64)now;};
    std::map<juce::String,std::vector<std::vector<juce::uint8>>> inbox;
    tx.sendHook=[&](const juce::String& ip,const juce::uint8* d,int n){inbox[ip].emplace_back(d,d+n);};
    std::array<int,StreamSender::kSources> ch;ch.fill(-1);ch[0]=0;ch[1]=1;
    tx.setSourceChannels(ch);
    StreamSender::Route a{"aa","10.0.0.1",{}},b{"bb","10.0.0.2",{}};
    a.gains[0]=1.0f;b.gains[0]=0.5f;b.gains[1]=0.5f;
    tx.setRoutes({a,b});
    tx.beginForTest(deviceRate,150);
    // deux « oiseaux »
    static std::vector<juce::int16> ringA(16384),ringB(16384);static std::vector<juce::uint8> lapA(16384),lapB(16384);
    stream_rx_t rxA,rxB;stream_rx_init(&rxA,ringA.data(),lapA.data(),16384);stream_rx_init(&rxB,ringB.data(),lapB.data(),16384);
    auto idx=[](double t){return stream_rx_index((juce::int64)t);};
    juce::int64 birdAt=idx(now);
    std::vector<float> in0(512),in1(512);const float* in[2]={in0.data(),in1.data()};
    double phase0=0,phase1=0;
    const int callbacks=(int)(seconds*deviceRate/512);
    bool stalled=false;
    for(int c=0;c<callbacks;++c)
    {
        for(int i=0;i<512;++i){in0[i]=0.5f*(float)std::sin(phase0);in1[i]=0.5f*(float)std::sin(phase1);
            phase0+=2*juce::MathConstants<double>::pi*440.0/deviceRate;phase1+=2*juce::MathConstants<double>::pi*1000.0/deviceRate;}
        now+=512.0/(deviceRate*(1.0+devicePpm*1e-6))*1e6; // carte son plus rapide que l'horloge maître de devicePpm
        if(stallAtUs>0&&!stalled&&now>stallAtUs){now+=100000.0;stalled=true;} // carte son bloquée 100 ms
        tx.processInputForTest(in,2,512);
        tx.pumpForTest();
        for(auto& [ip,list]:inbox)for(auto& p:list)
        {
            mapa_stream_header_t h;juce::int16 pcm[MAPA_STREAM_FRAMES*4];
            const int n=mapa_stream_parse(p.data(),p.size(),&h,pcm,MAPA_STREAM_FRAMES*4);
            require(n==MAPA_STREAM_FRAMES,"stream: packet parses");
            if(ip=="10.0.0.1"){if(res.firstT==0)res.firstT=h.t_master_first;res.indexA.push_back(stream_rx_index(h.t_master_first));res.seqA.push_back(h.seq);}
            stream_rx_write(ip=="10.0.0.1"?&rxA:&rxB,h.seq,stream_rx_index(h.t_master_first),pcm,n);
        }
        inbox.clear();
        while(birdAt+240<=idx(now))
        {
            float oa[240]={},ob[240]={};
            stream_rx_mix(&rxA,birdAt,oa,240,1.0f);stream_rx_mix(&rxB,birdAt,ob,240,1.0f);
            res.outA.insert(res.outA.end(),oa,oa+240);res.outB.insert(res.outB.end(),ob,ob+240);
            birdAt+=240;
        }
    }
    res.st=tx.stats();res.resyncs=rxA.resyncs;res.concealed=rxA.concealed;
    return res;
}
static void testStream()
{
    // ADPCM à 48 kHz, carte son 300 ppm plus rapide que l'horloge maître
    auto r=runStream(48000.0,300.0,20);
    require(std::abs(r.firstT-(1000000+150000+(juce::int64)(512.0/48000.0/1.0003*1e6)))<30,"stream: first packet dated capture + 150 ms");
    for(size_t i=1;i<r.indexA.size();++i)require(r.indexA[i]==r.indexA[i-1]+MAPA_STREAM_FRAMES&&r.seqA[i]==r.seqA[i-1]+1,"stream: indices and sequence contiguous");
    require(std::abs(r.st.driftPpm+300.0)<40.0,"stream: sound card drift followed (-300 ppm)");
    require(r.st.jumps==0&&r.st.droppedBlocks==0,"stream: no jump, nothing dropped");
    const size_t from=48000*15; // à 15 s : dérive suivie depuis longtemps
    require(r.resyncs==0,"stream: bird never resyncs");
    const double pa440=tonePower(r.outA,from,440.0),pa1000=tonePower(r.outA,from,1000.0);
    const double pb440=tonePower(r.outB,from,440.0),pb1000=tonePower(r.outB,from,1000.0);
    // sinus d'amplitude 0,5 : |X|/N = 0,25 -> puissance 0,0625
    std::cout<<"  stream levels A440 "<<std::sqrt(pa440)<<" A1000 "<<std::sqrt(pa1000)<<" B440 "<<std::sqrt(pb440)<<" B1000 "<<std::sqrt(pb1000)<<std::endl;
    require(std::abs(std::sqrt(pa440)-0.25)<0.01&&pa1000<1e-5,"stream: bird A receives source 1 at full gain only");
    require(std::abs(std::sqrt(pb440)-0.125)<0.01&&std::abs(std::sqrt(pb1000)-0.125)<0.01,"stream: bird B mixes both sources at half gain");
    // une carte son à 44,1 kHz : même hauteur après rééchantillonnage
    auto q=runStream(44100.0,0.0,5);
    require(std::abs(std::sqrt(tonePower(q.outA,48000*3,440.0))-0.25)<0.015,"stream: 44.1 kHz input resampled to 48 kHz, same pitch");
    // carte son bloquée 100 ms : rattrapage d'un coup, l'oiseau se recale une fois
    auto j=runStream(48000.0,0.0,4,2000000);
    require(j.st.jumps==1,"stream: stalled input caught up in one jump");
    for(size_t i=1;i<j.indexA.size();++i)require(j.indexA[i]==j.indexA[i-1]+MAPA_STREAM_FRAMES,"stream: indices stay contiguous after a jump");
    // écoute en régie : impulsion en entrée, ressort après 150 + 20 ms, seulement si activée
    {
        StreamSender tx;std::array<int,StreamSender::kSources> ch;ch.fill(-1);ch[0]=0;tx.setSourceChannels(ch);
        tx.beginForTest(48000.0,150);
        std::vector<float> inb(512),l(512),rr(512);const float* in[1]={inb.data()};float* out[2]={l.data(),rr.data()};
        auto run=[&](bool on){tx.setMonitor(on,20);int found=-1;
            for(int b=0;b<40;++b){std::fill(inb.begin(),inb.end(),0.0f);if(b==0)inb[10]=1.0f;tx.monitorForTest(in,1,out,2,512);
                for(int i=0;i<512;++i)if(l[(size_t)i]!=0.0f){require(found<0&&rr[(size_t)i]==l[(size_t)i],"monitor: one impulse on both outputs");found=b*512+i;}}
            return found;};
        tx.setMonitor(true,20);require(tx.monitorDelayFrames()==8160,"monitor: 150 + 20 ms in frames");
        require(run(true)==10+8160,"monitor: delayed by stream latency + offset");
        require(run(false)<0,"monitor: silent when off");
    }
    std::cout<<"Stream: ADPCM packets dated +150 ms, drift "<<r.st.driftPpm<<" ppm followed, DBAP mix per bird, 44.1 kHz input, stall recovered, régie monitor delayed 170 ms"<<std::endl;
}

int main(int argc,char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    if(argc>1&&juce::String(argv[1])=="--transport-v2")return transportV2Probe();
    if(argc>1&&juce::String(argv[1])=="--updater")return updaterProbe(argc,argv);
    testUpdateLogic();
    testStopReconciliation();
    testGainStaging();
    testRehearsalLoop();
    testConversion();
    testPreview();
    testRoles();
    testMontage();
    testPitchRender();
    testSpatial();
    testStream();
    MidiLearn midi(false);
    const MidiLearn::Target toggle{MidiLearn::Target::FxToggle,"bird",FxParameters::ReverbOn};
    const MidiLearn::Target knob{MidiLearn::Target::FxParameter,"bird",FxParameters::ReverbMix};
    const MidiLearn::Target play{MidiLearn::Target::Play,{}};
    int changes=0, actions=0, toggles=0, values=0;float last=0;
    midi.onMappingChanged=[&]{++changes;};
    midi.onControl=[&](const MidiLearn::Target& t,float norm){last=norm;if(t==play)++actions;else if(t==toggle)++toggles;else if(t==knob)++values;};
    midi.assignCC(play,1,20);
    for(int value:{0,127,127,80,0,127,0})midi.processMessage(juce::MidiMessage::controllerEvent(1,20,value));
    require(actions==2,"CC actions only trigger on rising edge");
    midi.startLearn(toggle);midi.processMessage(juce::MidiMessage::noteOn(2,60,(juce::uint8)100));
    require(toggles==0&&!midi.learningTarget(),"learn captures without toggling");
    midi.processMessage(juce::MidiMessage::noteOff(2,60));
    midi.processMessage(juce::MidiMessage::noteOn(2,60,(juce::uint8)100));
    midi.processMessage(juce::MidiMessage::noteOn(2,60,(juce::uint8)100));
    require(toggles==1&&last==-1,"one toggle per note press");
    midi.assignCC(toggle,3,21);midi.assignCC(knob,3,21);
    midi.processMessage(juce::MidiMessage::controllerEvent(3,21,127));
    require(toggles==2&&values==1,"one CC drives multiple targets");
    const auto saved=juce::JSON::parse(juce::JSON::toString(midi.toVar()));
    MidiLearn loaded(false);loaded.fromVar(saved);require(loaded.describe(knob)=="CC21 ch3","mapping survives JSON");
    require(loaded.describe(toggle)=="CC21 ch3","toggle mapping survives JSON");
    loaded.clear(knob);require(loaded.describe(toggle).isNotEmpty()&&loaded.describe(knob).isEmpty(),"removing one macro target preserves others");
    const int before=changes;midi.clear(knob);require(changes==before+1,"removal schedules persistence");
    { // affectation guidée : le potard qu'on vient d'affecter envoie encore, il n'est pas pris pour l'étape suivante
        MidiLearn g(false);const MidiLearn::Target a{MidiLearn::Target::FxParameter,{},FxParameters::Hpf},b{MidiLearn::Target::FxParameter,{},FxParameters::Lpf};
        g.startLearn(a);g.processMessage(juce::MidiMessage::controllerEvent(1,30,10));
        g.startLearn(b,true);g.processMessage(juce::MidiMessage::controllerEvent(1,30,11));
        require(g.learningTarget().has_value()&&g.describe(a)=="CC30 ch1"&&g.describe(b).isEmpty(),"chained learn ignores the control just learned");
        g.processMessage(juce::MidiMessage::controllerEvent(1,31,64));
        require(!g.learningTarget()&&g.describe(b)=="CC31 ch1","chained learn takes the next control");
        g.startLearn(a);g.processMessage(juce::MidiMessage::controllerEvent(1,31,64));
        require(g.describe(a)=="CC31 ch1","a plain learn accepts any control");
    }
    { // égaliseur de l'interface : un seul ON pour les filtres et l'EQ, copie des deux ensemble
        auto e=mapa_fx_defaults();e.filters_on=0;e.eq_on=0;
        require(!FxParameters::isOn(e,FxParameters::EqualizerOn)&&FxParameters::isToggle(FxParameters::EqualizerOn),"equalizer toggle reads OFF");
        FxParameters::set(e,FxParameters::EqualizerOn,1);require(e.filters_on&&e.eq_on,"equalizer ON switches filters and EQ on");
        e.eq_on=0;require(FxParameters::isOn(e,FxParameters::EqualizerOn),"equalizer reads ON if either part is on");
        FxParameters::set(e,FxParameters::EqualizerOn,0);require(!e.filters_on&&!e.eq_on,"equalizer OFF switches both off");
        auto src=mapa_fx_defaults();src.hpf_hz=150;src.eq[1].db=4;src.eq_on=1;src.filters_on=1;auto dst=mapa_fx_defaults();
        FxSettings::copyModule(dst,src,1);require(dst.hpf_hz==150&&dst.eq[1].db==4&&dst.filters_on&&dst.eq_on,"copying the equalizer carries filters and EQ");
        auto dst0=mapa_fx_defaults();FxSettings::copyModule(dst0,src,0);require(dst0.hpf_hz==150&&dst0.eq[1].db==mapa_fx_defaults().eq[1].db,"legacy filters-only copy still works");
        require(FxSummary::kColumns==4&&FxSummary::columnModule[0]==1&&FxSummary::columnToggle[0]==FxParameters::EqualizerOn,"interface shows four modules, equalizer first");
    }
    auto config=mapa_fx_defaults();
    for(const auto& spec:FxParameters::specs())for(float norm:{0.0f,.03f,.5f,1.0f}) {
        require(FxParameters::setNormalized(config,spec.id,norm),"FX target is known");
        require(mapa_fx_valid(&config),"MIDI maps every FX parameter into valid protocol range");
    }
    { // filtres : un seul contrôle, butée gauche = OFF, et HpfOn / LpfOn reprennent la fréquence mémorisée
        auto f=mapa_fx_defaults();
        FxParameters::setNormalized(f,FxParameters::Hpf,0.0f);require(f.hpf_hz==0,"filter control at its left stop = OFF");
        FxParameters::setNormalized(f,FxParameters::Hpf,(float)FxParameters::kFilterOffZone+.001f);require(f.hpf_hz>=20&&f.hpf_hz<=21,"just past the stop = 20 Hz");
        FxParameters::setNormalized(f,FxParameters::Hpf,1.0f);require(f.hpf_hz==20000,"right end = 20 kHz");
        FxParameters::set(f,FxParameters::Hpf,12);require(f.hpf_hz==0,"values under 20 Hz mean OFF");
        require(FxParameters::get(f,FxParameters::Hpf)==0&&FxParameters::get(f,FxParameters::HpfOn)==0,"OFF reads back as 0, no ghost value");
        FxParameters::set(f,FxParameters::HpfOn,1,120,9000);require(f.hpf_hz==120,"HpfOn restores the remembered frequency");
        FxParameters::set(f,FxParameters::HpfOn,0,120,9000);require(f.hpf_hz==0,"HpfOn off = OFF");
        FxParameters::set(f,FxParameters::LpfOn,1);require(f.lpf_hz==FxParameters::kDefaultLpfHz,"LpfOn without memory uses the default");
        require(std::abs(FxParameters::normalized(f,FxParameters::Hpf))<1e-6f,"normalised OFF is 0");
        f.hpf_hz=120;require(std::abs(FxParameters::normalized(f,FxParameters::Hpf)-(float)FxParameters::range(*FxParameters::spec(FxParameters::Hpf)).convertTo0to1(120))<1e-6f,"normalised value round-trips");
        require(mapa_fx_valid(&f),"filter edits stay within protocol range");
    }
    { // masque de modules : une session ancienne (module « retiré ») devient module OFF, masque complet
        auto old=mapa_fx_defaults();old.modules=MAPA_FX_REVERB|MAPA_FX_EQ;old.limiter=1;old.reverb=1;old.delay=1;old.ceiling_db=-4;
        FxSettings::adoptModules(old);
        require(old.modules==MAPA_FX_ALL&&old.limiter==0&&old.delay==0&&old.filters_on==0&&old.reverb==1&&old.eq_on==1,"absent modules become OFF, present ones keep their state");
        require(old.ceiling_db==-4,"parameters of an absent module are kept");
        auto same=mapa_fx_defaults();same.limiter=1;FxSettings::adoptModules(same);require(same.limiter==1&&same.modules==MAPA_FX_ALL,"a complete mask is left untouched");
    }
    { // machine d'état accusé / délai de la chaîne FX (FxStatus.h)
        NodeInfo b;b.mac="bird";b.everSeen=true;const double now=100000;b.lastSeenMs=now;b.fxProtocol=2;b.fxRevision=3;b.fxAck=3;b.fxAckMs=now-200;
        require(FxStatus::of(b,now,3500).kind==FxStatus::Confirmed,"fresh ack of current revision = confirmed");
        b.fx.limiter=1;b.limiterGain=.5f;const auto confirmed=FxStatus::of(b,now,3500);
        require(confirmed.limiterActive&&std::abs(confirmed.reductionDb-6.02f)<.05f,"limiter reduction read from gain");
        require(FxStatus::text(confirmed).contains("6.0 dB"),"status text shows reduction");
        b.fxAck=2;b.fxChangedMs=now-500;b.fxAckMs=now-700;require(FxStatus::of(b,now,3500).kind==FxStatus::Sending,"stale ack within 2 s = sending");
        b.fxChangedMs=now-2500;b.fxAckMs=now-2700;const auto late=FxStatus::of(b,now,3500);
        require(late.kind==FxStatus::NoResponse&&late.waitingMs>=2400,"no ack after 2 s = no response, with delay");
        require(FxStatus::text(late).startsWith("Sans r"_u8),"no-response text carries the delay");
        b.fxAck=3;b.fxAckMs=now-1600;b.fxChangedMs=0;require(FxStatus::of(b,now,3500).kind==FxStatus::Sending,"ack older than 1.5 s is no longer a confirmation");
        b.fxProtocol=1;require(FxStatus::of(b,now,3500).kind==FxStatus::OldFirmware,"protocol 1 = old firmware");
        b.lastSeenMs=now-5000;require(FxStatus::of(b,now,3500).kind==FxStatus::Offline,"timeout = offline before anything else");
        FxStatus::PeakHold hold;require(hold.update(2,now)==2&&hold.update(1,now+500)==2,"peak hold keeps the maximum for 2 s");
        require(hold.update(1,now+2600)==1&&hold.update(5,now+2700)==5,"peak hold drops after the hold time and follows a new maximum");
        require(FxStatus::formatReduction(2.34f)=="2.3 dB"&&FxStatus::formatSeconds(2600)=="3 s","reduction and delay formatting");
        auto c=mapa_fx_defaults();c.hpf_hz=120;require(FxSummary::lines(0,c,{}).first=="coupe-bas 120 Hz"&&FxSummary::line(0,c,{})=="120 Hz · OFF"_u8,"filter summary");
        require(FxSummary::lines(1,c,{}).first=="plat","flat EQ summary");c.eq[1].db=3;c.eq[1].hz=2000;require(FxSummary::lines(1,c,{}).first=="+3.0 dB @ 2 k","EQ summary names the loudest band");
        require(FxSummary::hzText(12000)=="12 k"&&FxSummary::hzText(1500)=="1.5 k"&&FxSummary::hzText(80)=="80 Hz","frequency formatting");
        require(!FxSummary::anyModuleOn(mapa_fx_config_t{})&&FxSummary::anyModuleOn(c),"any-module-on detection");
    }
    { // portée « oiseau sélectionné », sortes de sélection, reprise douce, garde de capacité
        using K=MidiLearn::Target;
        require(MidiScope::resolve({K::FxParameter,"",FxParameters::ReverbMix},"bird")=="bird","empty mac resolves to the selected bird");
        require(MidiScope::resolve({K::FxParameter,"other",FxParameters::ReverbMix},"bird")=="other","explicit mac wins");
        require(MidiScope::resolve({K::MasterGain,"",0},"bird").isEmpty()&&!MidiScope::isScoped(K::Play),"unscoped kinds never resolve to a bird");
        MidiLearn scoped(false);const K selectNode{K::SelectNode,"bird"},next{K::SelectNext,{}},scopedKnob{K::FxParameter,"",FxParameters::ReverbMix};
        int selects=0,nexts=0,knobs=0;scoped.onControl=[&](const K& t,float){if(t==selectNode)++selects;else if(t==next)++nexts;else if(t==scopedKnob)++knobs;};
        scoped.assignCC(selectNode,1,30);scoped.assignCC(next,1,31);scoped.assignCC(scopedKnob,1,32);
        for(int v:{127,127,0,127})scoped.processMessage(juce::MidiMessage::controllerEvent(1,30,v));
        require(selects==2,"SelectNode acts on rising edges only");
        scoped.processMessage(juce::MidiMessage::noteOn(1,40,(juce::uint8)90));scoped.startLearn(next);scoped.processMessage(juce::MidiMessage::noteOn(1,41,(juce::uint8)90));
        scoped.processMessage(juce::MidiMessage::noteOff(1,41));scoped.processMessage(juce::MidiMessage::noteOn(1,41,(juce::uint8)90));scoped.processMessage(juce::MidiMessage::noteOff(1,41));
        require(nexts==1&&scoped.describe(next).endsWith(" ch1"),"SelectNext learned from a note and fires once per press");
        scoped.processMessage(juce::MidiMessage::controllerEvent(1,32,64));require(knobs==1,"scoped parameter target receives its CC");
        const auto json=juce::JSON::parse(juce::JSON::toString(scoped.toVar()));MidiLearn again(false);again.fromVar(json);
        require(again.describe(selectNode)=="CC30 ch1"&&again.describe(scopedKnob)=="CC32 ch1"&&again.describe(next).isNotEmpty(),"new target kinds and empty macs survive JSON");
        require(scoped.effectiveTarget({K::FxParameter,"bird",1}).mac.isEmpty()&&scoped.effectiveTarget({K::MasterGain,"",0}).mac.isEmpty(),"preferred scope clears the mac of scoped kinds");
        scoped.setPreferSelectedScope(false);require(scoped.effectiveTarget({K::FxParameter,"bird",1}).mac=="bird","per-bird scope keeps the mac");
        MidiScope::SoftTakeover take;take.birdChanged("a");
        require(take.accept(7,.31f,.30f),"within 3 % of the current value: accepted at once");
        take.birdChanged("b");require(!take.accept(7,.9f,.3f)&&!take.accept(7,.6f,.3f),"far from the value: held while catching up");
        require(take.accept(7,.25f,.3f)&&take.accept(7,.9f,.3f),"crossing the value releases the parameter, then it follows freely");
        require(!take.accept(8,.9f,.3f),"another parameter of the same bird still has to catch up");
        take.birdChanged("c");require(!take.accept(7,.95f,.3f)&&take.accept(7,.3f,.3f),"a new bird re-arms the takeover");
        NodeInfo limited;limited.fxProtocol=2;limited.fxCapabilities=1;
        require(!MidiScope::toggleAllowed(limited,true,FxParameters::DelayOn)&&MidiScope::toggleAllowed(limited,true,FxParameters::LimiterOn)&&MidiScope::toggleAllowed(limited,false,FxParameters::DelayOn),"capability guard refuses echo on a node without it, only when online");
    }
    { // courbe de réponse : filtres Butterworth 12 dB/oct et biquads de l'EQ
        auto c=mapa_fx_defaults();c.hpf_hz=120;
        require(std::abs(FxResponse::filtersDb(c,120)+3.01)<.05,"high-pass is -3 dB at its cutoff");
        require(FxResponse::filtersDb(c,1200)>-.01&&FxResponse::filtersDb(c,12)<-39,"high-pass passes above and attenuates 40 dB a decade below");
        c.hpf_hz=0;c.lpf_hz=5000;require(std::abs(FxResponse::filtersDb(c,5000)+3.01)<.05&&FxResponse::filtersDb(c,500)>-.01,"low-pass mirrors the high-pass");
        c.filters_on=0;require(FxResponse::filtersDb(c,5000)==0,"bypassed filters are flat");
        c.eq[1]={1000,6,1};require(std::abs(FxResponse::eqDb(c,1000)-6)<.1&&std::abs(FxResponse::eqDb(c,20))<.1,"peak band adds its gain at its centre and nothing far away");
        require(std::abs(FxResponse::normToHz(FxResponse::hzToNorm(440))-440)<.01&&FxResponse::normToHz(0)==20&&FxResponse::normToHz(1)==20000,"log frequency scale round-trips");
    }
    { // copier / coller / préréglages : copie partielle par module, enveloppe d'échange, liste de préréglages
        auto src=mapa_fx_defaults();src.eq[1]={2000,3,1.2f};src.eq_on=0;src.hpf_hz=120;src.delay=1;src.delay_ms=333;src.modules=MAPA_FX_EQ;
        auto dst=mapa_fx_defaults();dst.hpf_hz=90;
        FxSettings::copyModule(dst,src,1);
        require(dst.eq[1].hz==2000&&dst.eq[1].db==3&&dst.eq_on==0&&dst.hpf_hz==120&&dst.delay==0&&dst.modules==MAPA_FX_ALL,"copying the equalizer carries filters and EQ only, with a complete mask");
        FxSettings::copyModule(dst,src,-1);require(dst.hpf_hz==120&&dst.delay_ms==333&&dst.modules==MAPA_FX_ALL,"copying the whole chain replaces everything, mask completed");
        const auto text=juce::JSON::toString(FxSettings::toExchangeVar(src,1,"Rouge-gorge"));
        mapa_fx_config_t back;int module=0;juce::String source;
        require(FxSettings::fromExchangeVar(juce::JSON::parse(text),back,module,source)&&module==1&&source=="Rouge-gorge"&&back.eq[1].hz==2000,"exchange envelope survives the system clipboard as text");
        require(!FxSettings::fromExchangeVar(juce::JSON::parse("{\"format\":\"mapa-session\"}"),back,module,source),"foreign JSON is refused");
        std::vector<FxSettings::Preset> presets{{"Voix",1,src},{"Scène"_u8,-1,dst}};
        const auto loaded=FxSettings::presetsFromVar(juce::JSON::parse(juce::JSON::toString(FxSettings::presetsToVar(presets))));
        require(loaded.size()==2&&loaded[0].name=="Voix"&&loaded[0].module==1&&loaded[1].module==-1&&loaded[1].fx.delay_ms==333,"presets round-trip through JSON");
    }
    NodeManager nodes;RoomSettings room;FileSyncService files(nodes);CueList cues(nodes);
    NodeInfo n;n.mac="bird";n.name="Test";n.fx=config;nodes.addKnownNode(n);
    auto stored=config;
    { auto partial=config;partial.modules=MAPA_FX_EQ;partial.hpf_hz=150;nodes.setFx(n.mac,partial);
      const auto s=nodes.snapshot();require(s[0].fx.modules==MAPA_FX_ALL&&s[0].fx.limiter==0&&s[0].fx.hpf_hz==150,"setFx always sends a complete module mask");
      require(s[0].lastHpfHz==150,"setFx remembers the last high-pass frequency");
      stored.hpf_hz=0;nodes.setFx(n.mac,stored);require(nodes.snapshot()[0].lastHpfHz==150,"switching the filter OFF keeps the memory"); }
    const auto dir=juce::File::getSpecialLocation(juce::File::tempDirectory).getNonexistentChildFile("mapa-session-test",{},false);
    require(dir.createDirectory().wasOk(),"create temporary test directory");
    const auto file=dir.getChildFile("session.json");
    room.fxColumn=2;room.fxPanelOpen=false;
    room.fxPresets.push_back({"Chant d'oiseau",1,config});
    require(ProjectStore::save(file,nodes,midi,room,files,cues),"atomic session save");
    room=RoomSettings{};
    const auto wave=dir.getChildFile("extra.wav");
    { juce::MemoryOutputStream out;out.write("RIFF",4);out.writeInt(40);out.write("WAVEfmt ",8);out.writeInt(16);
      out.writeShort(1);out.writeShort(1);out.writeInt(48000);out.writeInt(96000);out.writeShort(2);out.writeShort(16);
      out.write("data",4);out.writeInt(4);out.writeInt(0);wave.replaceWithData(out.getData(),out.getDataSize()); }
    files.addFiles(juce::Array<juce::File>{wave});require(files.library().size()==1,"test library populated");
    NodeInfo extra;extra.mac="extra";nodes.addKnownNode(extra);nodes.setFx(n.mac,mapa_fx_defaults());
    require(ProjectStore::load(file,nodes,loaded,room,files,cues),"session load");
    const auto snapshot=nodes.snapshot();require(snapshot.size()==1&&snapshot[0].mac=="bird","opening replaces rather than merges session nodes");
    require(mapa_fx_equal(&snapshot[0].fx,&stored),"reverb and module bypass survive session roundtrip");
    require(snapshot[0].lastHpfHz==150&&snapshot[0].fx.hpf_hz==0,"remembered filter frequency survives the session independently of the OFF state");
    require(files.library().empty(),"session open replaces the library");
    require(room.fxColumn==2&&!room.fxPanelOpen,"effects panel module and folded state survive the session");
    require(room.fxPresets.size()==1&&room.fxPresets[0].name=="Chant d'oiseau"&&room.fxPresets[0].module==1,"session presets survive the session");
    const auto invalid=dir.getChildFile("invalid.json");invalid.replaceWithText("{\"format\":\"mapa-session\",\"version\":99}");
    require(!ProjectStore::load(invalid,nodes,loaded,room,files,cues)&&nodes.snapshot().size()==1,"invalid session leaves current data untouched");
    dir.deleteRecursively();
    std::cout<<"MIDI: learn, notes, CC edge, macros, persistence and FX ranges OK; FX status machine OK; sessions: atomic save, replacement and invalid input OK"<<std::endl;
}
