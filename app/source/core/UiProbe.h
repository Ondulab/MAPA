#pragma once

#include <JuceHeader.h>
#include <typeinfo>
#include <objc/runtime.h>
#include <objc/message.h>
#include "Text.h"
#include "ui/MapaTheme.h"

/**
 * Sonde d'interface pour les tests sans souris (tools/ui_test/probe.py).
 *
 * Active seulement si l'app est lancée avec `--ui-probe PORT` : elle écoute des commandes texte en UDP sur
 * 127.0.0.1 et les injecte directement dans les fenêtres JUCE (ComponentPeer::handleMouseEvent, handleKeyPress),
 * sans passer par le serveur de fenêtres : le vrai curseur ne bouge pas et l'app n'a pas besoin d'être active.
 * Pour que JUCE se comporte comme avec une vraie souris, la sonde détourne quatre appels AppKit dans ce processus
 * (mode test uniquement) : +[NSEvent mouseLocation] renvoie le pointeur fantôme (survol, menus et infobulles le
 * suivent), -[NSApplication isActive] et -[NSWindow isKeyWindow] répondent oui (sinon les menus se ferment dès que
 * l'app n'est pas active), -[NSCursor set] ne change plus le curseur de l'utilisateur. Conséquence : avec la sonde,
 * l'app ignore la vraie souris. Reste une condition : JUCE demande au serveur de fenêtres quelle fenêtre est au-dessus
 * du point, donc les fenêtres de l'app ne doivent être recouvertes par aucune autre (les placer sur l'écran virtuel
 * de tools/ui_test/vdisplay avec `winmove`). La commande `shot` rend toutes les fenêtres de l'app (menus et
 * infobulles compris) dans une image, avec un halo lime à la position du pointeur fantôme.
 *
 * Commandes (coordonnées écran en points, modificateurs cmd / shift / ctrl / alt) :
 *   move x y · down x y [right] [mods] · up x y · click x y [mods] · dblclick x y · rclick x y · drag x1 y1 x2 y2 [pas]
 *   (« move » garde le bouton enfoncé par « down » : down, move…, shot, up = capturer l'état pendant un glisser)
 *   wheel x y delta · key NOM|CAR [mods] (esc, return, space, tab, left, right, up, down, delete, ou un caractère)
 *   text CHAÎNE · shot CHEMIN.png [échelle] · windows · winmove NOM x y [l h] · ping
 * Chaque commande reçoit une réponse (« ok … » ou « err … »).
 */
class UiProbe : private juce::Timer
{
public:
    static void startIfRequested (const juce::String& commandLine)
    {
        const auto args = juce::StringArray::fromTokens (commandLine, true);
        const int i = args.indexOf ("--ui-probe");
        if (i < 0 || i + 1 >= args.size()) return;
        const int port = args[i + 1].getIntValue();
        if (port <= 0) return;
        static UiProbe probe;
        probe.start (port);
    }

private:
    UiProbe() = default;

    void start (int port)
    {
        if (! socket.bindToPort (port, "127.0.0.1")) { juce::Logger::writeToLog ("UiProbe : port " + juce::String (port) + " indisponible"); return; }
        juce::Logger::writeToLog ("UiProbe : écoute sur 127.0.0.1:"_u8 + juce::String (port));
        NativeHooks::install();
        startTimer (15);
    }

    // --- détournements AppKit (runtime Objective-C en C, le fichier reste du C++)
    struct NativeHooks
    {
        struct NSPointLike { double x, y; }; // même disposition que NSPoint (CoreGraphics n'est pas inclus : MacTypes.h entre en conflit avec juce::Point)
        static inline NSPointLike ghostAppKit { -10000, -10000 }; // repère AppKit : origine en bas à gauche de l'écran principal
        static NSPointLike mouseLocation (id, SEL) { return ghostAppKit; }
        static BOOL yes (id, SEL) { return YES; }
        static void noop (id, SEL) {}

        // +[NSWindow windowNumberAtPoint:belowWindowWithWindowNumber:] : JUCE demande au serveur de fenêtres quelle
        // fenêtre est sous le pointeur ; en test, on répond d'après les seules fenêtres de l'app (ordre d'empilement).
        // Plus besoin d'écran virtuel, et le pilotage marche écran verrouillé ou fenêtre recouverte.
        struct NSRectLike { double x, y, w, h; };
        static long windowAtPoint (id, SEL, NSPointLike p, long)
        {
            auto* send = (void*) objc_msgSend; // arm64 : les structures reviennent directement
            id app = ((id (*) (id, SEL)) send) ((id) objc_getClass ("NSApplication"), sel_registerName ("sharedApplication"));
            id windows = ((id (*) (id, SEL)) send) (app, sel_registerName ("orderedWindows"));
            const auto n = ((unsigned long (*) (id, SEL)) send) (windows, sel_registerName ("count"));
            for (unsigned long i = 0; i < n; ++i)
            {
                id w = ((id (*) (id, SEL, unsigned long)) send) (windows, sel_registerName ("objectAtIndex:"), i);
                if (! ((BOOL (*) (id, SEL)) send) (w, sel_registerName ("isVisible"))) continue;
                const auto f = ((NSRectLike (*) (id, SEL)) send) (w, sel_registerName ("frame"));
                if (p.x >= f.x && p.x < f.x + f.w && p.y >= f.y && p.y < f.y + f.h)
                    return ((long (*) (id, SEL)) send) (w, sel_registerName ("windowNumber"));
            }
            return 0;
        }

        static void install()
        {
            hook (true,  "NSWindow",      "windowNumberAtPoint:belowWindowWithWindowNumber:", (IMP) windowAtPoint);
            hook (true,  "NSEvent",       "mouseLocation", (IMP) mouseLocation);
            hook (false, "NSApplication", "isActive",      (IMP) yes);
            hook (false, "NSWindow",      "isKeyWindow",   (IMP) yes);
            hook (false, "NSCursor",      "set",           (IMP) noop);
        }

        static void hook (bool classMethod, const char* cls, const char* sel, IMP imp)
        {
            auto* c = objc_getClass (cls);
            auto* m = classMethod ? class_getClassMethod (c, sel_registerName (sel)) : class_getInstanceMethod (c, sel_registerName (sel));
            if (m != nullptr) method_setImplementation (m, imp);
            else juce::Logger::writeToLog (juce::String ("UiProbe : méthode introuvable "_u8) + cls + " " + sel);
        }

        static void setGhost (juce::Point<float> screen)
        {
            float mainHeight = 0;
            if (auto* primary = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay()) mainHeight = primary->logicalBounds.getHeight();
            ghostAppKit = { (double) screen.x, (double) (mainHeight - screen.y) };
        }
    };

    void timerCallback() override
    {
        for (int n = 0; n < 50 && socket.waitUntilReady (true, 0) > 0; ++n)
        {
            char buffer[2048];
            juce::String ip; int port = 0;
            const int len = socket.read (buffer, sizeof buffer - 1, false, ip, port);
            if (len <= 0) break;
            buffer[len] = 0;
            const auto reply = execute (juce::String::fromUTF8 (buffer, len).trim());
            socket.write (ip, port, reply.toRawUTF8(), (int) reply.getNumBytesAsUTF8());
        }
    }

    // --- commandes
    juce::String execute (const juce::String& line)
    {
        auto t = juce::StringArray::fromTokens (line, true);
        if (t.isEmpty()) return "err vide";
        const auto cmd = t[0];
        auto num = [&] (int k) { return (float) t[k].getDoubleValue(); };
        auto modsFrom = [&] (int from) { juce::ModifierKeys m; for (int k = from; k < t.size(); ++k) m = m.withFlags (modFlag (t[k])); return m; };
        try
        {
            if (cmd == "ping") return "ok";
            if (cmd == "windows") return listWindows();
            if (cmd == "winmove")
            {
                for (int i = 0; i < juce::ComponentPeer::getNumPeers(); ++i)
                    if (auto* peer = juce::ComponentPeer::getPeer (i))
                        if (peer->getComponent().getName().containsIgnoreCase (t[1].unquoted()))
                        {
                            auto& c = peer->getComponent();
                            if (t.size() > 5) c.setBounds ((int) num (2), (int) num (3), (int) num (4), (int) num (5));
                            else c.setTopLeftPosition ((int) num (2), (int) num (3));
                            const auto b = peer->getBounds();
                            return "ok " + juce::String (b.getX()) + " " + juce::String (b.getY()) + " " + juce::String (b.getWidth()) + " " + juce::String (b.getHeight());
                        }
                return "err fenêtre introuvable : "_u8 + t[1];
            }
            if (cmd == "move") return mouse ({ num (1), num (2) }, modsFrom (3).withFlags (buttons)); // garde le bouton enfoncé par « down »
            if (cmd == "down") { buttons = t.contains ("right") ? juce::ModifierKeys::rightButtonModifier : juce::ModifierKeys::leftButtonModifier; return mouse ({ num (1), num (2) }, modsFrom (3).withFlags (buttons)); }
            if (cmd == "up") { buttons = 0; return mouse ({ num (1), num (2) }, modsFrom (3)); }
            if (cmd == "click" || cmd == "dblclick" || cmd == "rclick")
            {
                const juce::Point<float> p { num (1), num (2) };
                const auto base = cmd == "rclick" ? juce::ModifierKeys (juce::ModifierKeys::rightButtonModifier) : modsFrom (3).withFlags (juce::ModifierKeys::leftButtonModifier);
                const int clicks = cmd == "dblclick" ? 2 : 1;
                buttons = 0;
                mouse (p, base.withoutMouseButtons());
                for (int c = 0; c < clicks; ++c) { mouse (p, base); mouse (p, base.withoutMouseButtons()); }
                return "ok";
            }
            if (cmd == "drag")
            {
                const juce::Point<float> a { num (1), num (2) }, b { num (3), num (4) };
                const int steps = t.size() > 5 ? juce::jmax (1, t[5].getIntValue()) : 12;
                buttons = 0;
                mouse (a, {}); mouse (a, juce::ModifierKeys::leftButtonModifier);
                for (int s = 1; s <= steps; ++s) mouse (a + (b - a) * ((float) s / (float) steps), juce::ModifierKeys::leftButtonModifier);
                mouse (b, {});
                return "ok";
            }
            if (cmd == "wheel")
            {
                const juce::Point<float> p { num (1), num (2) };
                mouse (p, {});
                if (auto* peer = peerAt (p))
                {
                    juce::MouseWheelDetails w; w.deltaX = 0; w.deltaY = num (3) * 0.1f; w.isReversed = false; w.isSmooth = false; w.isInertial = false;
                    peer->handleMouseWheel (juce::MouseInputSource::InputSourceType::mouse, peer->globalToLocal (p), juce::Time::currentTimeMillis(), w);
                    return "ok";
                }
                return "err aucune fenêtre sous ce point"_u8;
            }
            if (cmd == "key" || cmd == "text")
            {
                if (cmd == "text") { for (auto ch : t[1]) sendKey (keyFor (juce::String::charToString (ch)), {}, ch); return "ok"; }
                const auto mods = modsFrom (2);
                const juce::juce_wchar ch = t[1].length() == 1 ? t[1][0] : 0;
                sendKey (keyFor (t[1]), mods, mods.isAnyModifierKeyDown() ? 0 : ch);
                return "ok";
            }
            if (cmd == "shot") return snapshot (t[1], t.size() > 2 ? (float) t[2].getDoubleValue() : 1.0f);
        }
        catch (...) { return "err exception"; }
        return "err commande inconnue : " + cmd;
    }

    static int modFlag (const juce::String& s)
    {
        if (s == "cmd") return juce::ModifierKeys::commandModifier;
        if (s == "shift") return juce::ModifierKeys::shiftModifier;
        if (s == "ctrl") return juce::ModifierKeys::ctrlModifier;
        if (s == "alt") return juce::ModifierKeys::altModifier;
        return 0;
    }

    static int keyFor (const juce::String& name)
    {
        using K = juce::KeyPress;
        static const std::map<juce::String, int> named {
            { "esc", K::escapeKey }, { "return", K::returnKey }, { "enter", K::returnKey }, { "space", K::spaceKey }, { "tab", K::tabKey },
            { "left", K::leftKey }, { "right", K::rightKey }, { "up", K::upKey }, { "down", K::downKey }, { "delete", K::deleteKey }, { "backspace", K::backspaceKey } };
        if (const auto it = named.find (name.toLowerCase()); it != named.end()) return it->second;
        if (name.length() == 1) return (int) juce::CharacterFunctions::toUpperCase (name[0]);
        return name.getIntValue();
    }

    // --- injection
    static juce::ComponentPeer* peerAt (juce::Point<float> screen)
    {
        for (int i = juce::ComponentPeer::getNumPeers(); --i >= 0;) // les derniers créés (menus, infobulles) sont au-dessus
            if (auto* peer = juce::ComponentPeer::getPeer (i))
                if (peer->getComponent().isVisible() && peer->getBounds().contains (screen.toInt()))
                    return peer;
        return nullptr;
    }

    juce::String mouse (juce::Point<float> screen, juce::ModifierKeys mods)
    {
        ghost = screen;
        NativeHooks::setGhost (screen);
        auto* peer = peerAt (screen);
        if (peer == nullptr) peer = lastPeer; // glisser sorti de la fenêtre : on reste sur la dernière
        if (peer == nullptr) return "err aucune fenêtre sous "_u8 + juce::String (screen.x) + "," + juce::String (screen.y) + " (" + juce::String (juce::ComponentPeer::getNumPeers()) + " fenêtres)"_u8;
        if (mods.isAnyMouseButtonDown()) lastPeer = peer;
        juce::ModifierKeys::currentModifiers = mods;
        const auto local = peer->globalToLocal (screen);
        peer->handleMouseEvent (juce::MouseInputSource::InputSourceType::mouse, local, mods,
                                juce::MouseInputSource::defaultPressure, juce::MouseInputSource::defaultOrientation, juce::Time::currentTimeMillis());
        // réponse : fenêtre, point local et composant que JUCE considère sous le pointeur (« rien » = fenêtre recouverte)
        auto* under = juce::Desktop::getInstance().getMainMouseSource().getComponentUnderMouse();
        const auto name = under == nullptr ? juce::String ("rien") : under->getName().isNotEmpty() ? under->getName() : juce::String (typeid (*under).name());
        return "ok " + peer->getComponent().getName() + " " + juce::String ((int) local.x) + "," + juce::String ((int) local.y) + " sur " + name;
    }

    void sendKey (int code, juce::ModifierKeys mods, juce::juce_wchar textChar)
    {
        const juce::KeyPress kp (code, mods, textChar);
        juce::ModifierKeys::currentModifiers = mods;
        // destinataire : le composant focalisé s'il existe, sinon le contenu de la dernière fenêtre touchée (ou la première)
        if (auto* focused = juce::Component::getCurrentlyFocusedComponent())
        {
            if (auto* peer = focused->getPeer()) { peer->handleKeyUpOrDown (true); peer->handleKeyPress (kp); peer->handleKeyUpOrDown (false); return; }
        }
        auto* peer = lastPeer != nullptr ? lastPeer : (juce::ComponentPeer::getNumPeers() > 0 ? juce::ComponentPeer::getPeer (0) : nullptr);
        if (peer == nullptr) return;
        juce::Component* target = &peer->getComponent();
        if (auto* w = dynamic_cast<juce::ResizableWindow*> (target)) if (auto* c = w->getContentComponent()) target = c;
        for (auto* c = target; c != nullptr; c = c->getParentComponent())
            if (c->keyPressed (kp)) return;
    }

    static juce::String listWindows()
    {
        juce::String s ("ok");
        for (int i = 0; i < juce::ComponentPeer::getNumPeers(); ++i)
            if (auto* peer = juce::ComponentPeer::getPeer (i))
            {
                const auto b = peer->getBounds();
                s << "\n" << peer->getComponent().getName() << "\t" << b.getX() << " " << b.getY() << " " << b.getWidth() << " " << b.getHeight() << (peer->getComponent().isVisible() ? "" : "\tcachée"_u8);
            }
        return s;
    }

    juce::String snapshot (const juce::String& path, float scale)
    {
        juce::Rectangle<int> all;
        for (int i = 0; i < juce::ComponentPeer::getNumPeers(); ++i)
            if (auto* peer = juce::ComponentPeer::getPeer (i))
                if (peer->getComponent().isVisible()) all = all.isEmpty() ? peer->getBounds() : all.getUnion (peer->getBounds());
        if (all.isEmpty()) return "err aucune fenêtre"_u8;
        all = all.withSizeKeepingCentre (juce::jmin (all.getWidth(), 4096), juce::jmin (all.getHeight(), 4096));
        juce::Image canvas (juce::Image::ARGB, juce::roundToInt ((float) all.getWidth() * scale), juce::roundToInt ((float) all.getHeight() * scale), true);
        juce::Graphics g (canvas);
        g.addTransform (juce::AffineTransform::scale (scale));
        g.fillAll (juce::Colours::black);
        for (int i = 0; i < juce::ComponentPeer::getNumPeers(); ++i) // ordre de création : menus et infobulles par-dessus
            if (auto* peer = juce::ComponentPeer::getPeer (i))
            {
                auto& c = peer->getComponent();
                if (! c.isVisible()) continue;
                const auto b = peer->getBounds();
                const auto image = c.createComponentSnapshot (c.getLocalBounds(), true, scale);
                g.drawImage (image, b.translated (-all.getX(), -all.getY()).toFloat(), juce::RectanglePlacement::stretchToFit);
            }
        if (all.contains (ghost.toInt())) // halo du pointeur fantôme
        {
            const auto p = ghost - all.getPosition().toFloat();
            g.setColour (MapaTheme::kHandle.withAlpha (0.28f)); g.fillEllipse (juce::Rectangle<float> (40, 40).withCentre (p));
            g.setColour (MapaTheme::kHandle); g.drawEllipse (juce::Rectangle<float> (40, 40).withCentre (p), 2.5f);
            g.setColour (juce::Colours::white); g.fillEllipse (juce::Rectangle<float> (6, 6).withCentre (p));
        }
        juce::File file (path);
        file.getParentDirectory().createDirectory();
        juce::FileOutputStream out (file);
        if (out.failedToOpen()) return "err écriture impossible : "_u8 + path;
        out.setPosition (0); out.truncate();
        juce::PNGImageFormat().writeImageToStream (canvas, out);
        return "ok " + juce::String (all.getX()) + " " + juce::String (all.getY()) + " " + juce::String (all.getWidth()) + " " + juce::String (all.getHeight());
    }

    juce::DatagramSocket socket { false };
    juce::Point<float> ghost;
    juce::ComponentPeer* lastPeer = nullptr;
    int buttons = 0; // bouton tenu entre « down » et « up »
};
