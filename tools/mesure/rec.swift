// MAPA — enregistreur CoreAudio minimal, à empaqueter en .app (voir build_rec.sh).
// Usage : MapaRec <sous-chaîne du nom du périphérique> <secondes> <fichier.caf>
// Écrit le flux d'entrée au format natif (float32, fréquence du périphérique)
// et un journal <fichier.caf>.log avec le nombre de trames réellement écrites.
// Lancé depuis un terminal sous bac à sable, la capture est tronquée ; lancé
// par « open » en .app signée, macOS demande l'autorisation micro une fois.
import AVFoundation
import CoreAudio
import Foundation

func deviceID(named wanted: String) -> AudioDeviceID? {
    var addr = AudioObjectPropertyAddress(mSelector: kAudioHardwarePropertyDevices,
                                          mScope: kAudioObjectPropertyScopeGlobal,
                                          mElement: kAudioObjectPropertyElementMain)
    var size: UInt32 = 0
    AudioObjectGetPropertyDataSize(AudioObjectID(kAudioObjectSystemObject), &addr, 0, nil, &size)
    var ids = [AudioDeviceID](repeating: 0, count: Int(size) / MemoryLayout<AudioDeviceID>.size)
    AudioObjectGetPropertyData(AudioObjectID(kAudioObjectSystemObject), &addr, 0, nil, &size, &ids)
    for id in ids {
        var nameAddr = AudioObjectPropertyAddress(mSelector: kAudioObjectPropertyName,
                                                  mScope: kAudioObjectPropertyScopeGlobal,
                                                  mElement: kAudioObjectPropertyElementMain)
        var name: CFString = "" as CFString
        var nsize = UInt32(MemoryLayout<CFString>.size)
        let st = withUnsafeMutablePointer(to: &name) { p in
            AudioObjectGetPropertyData(id, &nameAddr, 0, nil, &nsize, p)
        }
        if st == noErr && (name as String).contains(wanted) { return id }
    }
    return nil
}

let args = CommandLine.arguments
guard args.count == 4, let secs = Double(args[2]) else {
    print("usage: MapaRec <périphérique> <secondes> <fichier.caf>"); exit(2)
}
guard let dev = deviceID(named: args[1]) else {
    try? "périphérique introuvable : \(args[1])\n".write(toFile: args[3] + ".log", atomically: true, encoding: .utf8)
    print("périphérique introuvable : \(args[1])"); exit(1)
}

let engine = AVAudioEngine()
let input = engine.inputNode
var devVar = dev
let st = AudioUnitSetProperty(input.audioUnit!, kAudioOutputUnitProperty_CurrentDevice,
                              kAudioUnitScope_Global, 0, &devVar, UInt32(MemoryLayout<AudioDeviceID>.size))
if st != noErr { print("impossible de sélectionner le périphérique (\(st))"); exit(1) }
let fmt = input.inputFormat(forBus: 0)
let url = URL(fileURLWithPath: args[3])
let file = try AVAudioFile(forWriting: url, settings: fmt.settings)
var frames: Int64 = 0
input.installTap(onBus: 0, bufferSize: 8192, format: fmt) { buf, _ in
    do { try file.write(from: buf); frames += Int64(buf.frameLength) } catch { }
}
try engine.start()
var log = "enregistrement : \(args[1]) à \(Int(fmt.sampleRate)) Hz, \(fmt.channelCount) canaux, \(secs) s\n"
print(log, terminator: ""); fflush(stdout)
Thread.sleep(forTimeInterval: secs)
engine.stop()
input.removeTap(onBus: 0)
log += "écrit \(frames) trames = \(Double(frames) / fmt.sampleRate) s\n"
print(log, terminator: "")
try? log.write(toFile: args[3] + ".log", atomically: true, encoding: .utf8)
