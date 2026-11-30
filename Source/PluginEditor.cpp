#include "PluginEditor.h"

namespace
{
    const juce::Colour bg      (0xff1e2127);
    const juce::Colour panel   (0xff2a2e36);
    const juce::Colour accent  (0xff4fb3ff);   // capture
    const juce::Colour accent2 (0xff7ee0a1);   // send
    const juce::Colour accent3 (0xffc7a6ff);   // track / output
    const juce::Colour accent4 (0xffffc46b);   // track routing
    const juce::Colour textDim (0xffa0a7b4);
    const juce::Colour warnCol (0xffffb454);
    const juce::Colour errCol  (0xffff6b6b);

    constexpr float meterMinDb = -60.0f, meterMaxDb = 6.0f;

    void setupKnob (juce::Slider& s, juce::Colour c)
    {
        s.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
        s.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 64, 16);
        s.setColour (juce::Slider::rotarySliderFillColourId, c);
        s.setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
        s.setColour (juce::Slider::textBoxTextColourId, juce::Colours::white);
    }

    void setupHeading (juce::Label& l)
    {
        l.setColour (juce::Label::textColourId, juce::Colours::white);
        l.setFont (juce::FontOptions (13.5f, juce::Font::bold));
    }

    void setupSubHeading (juce::Label& l)
    {
        l.setColour (juce::Label::textColourId, textDim);
        l.setFont (juce::FontOptions (12.0f, juce::Font::bold));
    }

    void setupStatus (juce::Label& l)
    {
        l.setColour (juce::Label::textColourId, textDim);
        l.setFont (juce::FontOptions (12.0f));
        l.setJustificationType (juce::Justification::topLeft);
        l.setMinimumHorizontalScale (1.0f);
    }

    void setupToggle (juce::TextButton& b, juce::Colour on, const juce::String& name)
    {
        b.setClickingTogglesState (true);
        b.setColour (juce::TextButton::buttonColourId, juce::Colour (0xff3a3f4a));
        b.setColour (juce::TextButton::buttonOnColourId, on);
        b.setColour (juce::TextButton::textColourOffId, textDim);
        b.setColour (juce::TextButton::textColourOnId, juce::Colour (0xff10131a));
        b.onStateChange = [&b, name] { b.setButtonText (name + (b.getToggleState() ? "  ON" : "  OFF")); };
        b.setButtonText (name + "  ON");
    }

    juce::String dbText (float gain)
    {
        if (gain <= 0.0f)
            return "-inf";
        return juce::String (juce::Decibels::gainToDecibels (gain), 1);
    }
}

//==============================================================================
void LevelMeter::push (float peak)
{
    level = std::max (peak, level * 0.82f);

    if (peak >= hold)
    {
        hold = peak;
        holdTicks = 30;   // ~1 s at the editor's 30 Hz refresh
    }
    else if (--holdTicks <= 0)
    {
        hold *= 0.92f;
    }

    repaint();
}

void LevelMeter::paint (juce::Graphics& g)
{
    auto b = getLocalBounds().toFloat();
    g.setColour (juce::Colour (0xff14161b));
    g.fillRoundedRectangle (b, 3.0f);

    auto toY = [&b] (float gain)
    {
        const float db = juce::Decibels::gainToDecibels (gain, meterMinDb);
        const float norm = juce::jlimit (0.0f, 1.0f, (db - meterMinDb) / (meterMaxDb - meterMinDb));
        return b.getBottom() - norm * b.getHeight();
    };

    juce::ColourGradient grad (juce::Colour (0xff2fbf71), 0.0f, b.getBottom(), juce::Colour (0xffff4d4d), 0.0f, b.getY(), false);
    grad.addColour (0.78, juce::Colour (0xff7ee06a));
    grad.addColour (0.86, juce::Colour (0xffffd34d));
    g.setGradientFill (grad);

    const float y = toY (level);
    g.fillRect (juce::Rectangle<float> (b.getX() + 2.0f, y, b.getWidth() - 4.0f, b.getBottom() - y).reduced (0.0f, 1.0f));

    g.setColour (juce::Colours::white.withAlpha (0.25f));
    g.drawHorizontalLine ((int) toY (1.0f), b.getX(), b.getRight());

    if (hold > 0.0f)
    {
        g.setColour (hold >= 1.0f ? errCol : juce::Colours::white.withAlpha (0.85f));
        g.fillRect (b.getX() + 2.0f, toY (hold) - 1.0f, b.getWidth() - 4.0f, 2.0f);
    }
}

//==============================================================================
PeerList::PeerList()
{
    viewport.setViewedComponent (&content, false);
    viewport.setScrollBarsShown (true, false);
    addAndMakeVisible (viewport);

    empty.setText ("No other Ablerouter yet.\nAdd Ablerouter to another track.", juce::dontSendNotification);
    empty.setJustificationType (juce::Justification::centred);
    empty.setColour (juce::Label::textColourId, textDim);
    empty.setFont (juce::FontOptions (12.0f));
    addChildComponent (empty);
}

void PeerList::setPeers (const std::vector<TrackBus::PeerInfo>& peers, bool isFromList)
{
    rows.clear();

    for (const auto& p : peers)
    {
        const bool mine    = isFromList ? p.iReceive : p.iSend;
        const bool theirs  = isFromList ? p.peerSendsToMe : p.peerReceivesFromMe;
        const bool blocked = isFromList ? p.blockedFromPeer : p.blockedToPeer;

        juce::String text = p.name;
        if (blocked)
            text << "   (blocked: would make a loop)";
        else if (theirs && ! mine)
            text << (isFromList ? "   (set in its TO list)" : "   (set in its FROM list)");

        auto b = std::make_unique<juce::ToggleButton> (text);
        b->setToggleState (mine || theirs, juce::dontSendNotification);
        b->setColour (juce::ToggleButton::tickColourId, blocked ? errCol : accent4);
        b->setColour (juce::ToggleButton::textColourId, blocked ? errCol : juce::Colours::white);

        // A link made on the other plugin is changed there, not here.
        if (theirs && ! mine)
            b->setEnabled (false);

        const auto uid = p.uid;
        auto* raw = b.get();
        b->onClick = [this, uid, raw] { if (onToggle) onToggle (uid, raw->getToggleState()); };

        content.addAndMakeVisible (*b);
        rows.push_back (std::move (b));
    }

    empty.setVisible (rows.empty());
    resized();
}

void PeerList::paint (juce::Graphics& g)
{
    g.setColour (juce::Colour (0xff1f2228));
    g.fillRoundedRectangle (getLocalBounds().toFloat(), 4.0f);
}

void PeerList::resized()
{
    viewport.setBounds (getLocalBounds().reduced (4));
    empty.setBounds (getLocalBounds());

    const int rowH = 24;
    const int w = viewport.getWidth() - viewport.getScrollBarThickness();
    content.setSize (w, std::max (viewport.getHeight(), (int) rows.size() * rowH));

    int y = 0;
    for (auto& r : rows)
    {
        r->setBounds (4, y, w - 8, rowH);
        y += rowH;
    }
}

//==============================================================================
AblerouterEditor::AblerouterEditor (AblerouterProcessor& p)
    : AudioProcessorEditor (&p), proc (p)
{
    // --- Device rows
    for (auto* l : { &captureLabel, &sendLabel, &tracksLabel })
    {
        setupHeading (*l);
        addAndMakeVisible (*l);
    }

    addAndMakeVisible (captureBox);
    captureBox.onChange = [this]
    {
        const int index = captureBox.getSelectedId() - 1;
        if (juce::isPositiveAndBelow (index, captureIds.size()))
            proc.setCaptureDeviceId (captureIds[index]);
        silentTicks = 0;
        updateWarning();
    };

    addAndMakeVisible (sendBox);
    sendBox.onChange = [this]
    {
        const int index = sendBox.getSelectedId() - 1;
        if (juce::isPositiveAndBelow (index, sendValues.size()))
            proc.setSendDevice (sendValues[index]);
        updateWarning();
    };

    addAndMakeVisible (refreshButton);
    refreshButton.onClick = [this] { refreshDevices(); };

    setupToggle (captureButton, accent, "CAPTURE");
    setupToggle (sendButton, accent2, "SEND");
    setupToggle (trkFromButton, accent4, "FROM");
    setupToggle (trkToButton, accent4, "TO");
    for (auto* b : { &captureButton, &sendButton, &trkFromButton, &trkToButton })
        addAndMakeVisible (*b);

    captureOnAtt = std::make_unique<ButtonAttachment> (proc.apvts, "extOn", captureButton);
    sendOnAtt    = std::make_unique<ButtonAttachment> (proc.apvts, "sendOn", sendButton);
    trkFromOnAtt = std::make_unique<ButtonAttachment> (proc.apvts, "trkFromOn", trkFromButton);
    trkToOnAtt   = std::make_unique<ButtonAttachment> (proc.apvts, "trkToOn", trkToButton);

    // An attachment that finds the button already in the parameter's state changes nothing and
    // fires no callback, so set every label from the actual state once here.
    for (auto* b : { &captureButton, &sendButton, &trkFromButton, &trkToButton })
        b->onStateChange();

    for (auto* l : { &captureStatus, &sendStatus, &trackStatus })
    {
        setupStatus (*l);
        addAndMakeVisible (*l);
    }

    // --- Track routing
    for (auto* l : { &nameLabel, &fromLabel, &toLabel })
    {
        setupSubHeading (*l);
        addAndMakeVisible (*l);
    }

    nameEditor.setText (proc.getCustomName(), juce::dontSendNotification);
    nameEditor.setTextToShowWhenEmpty ("(Live track name)", textDim);
    nameEditor.setColour (juce::TextEditor::backgroundColourId, juce::Colour (0xff1f2228));
    nameEditor.setColour (juce::TextEditor::outlineColourId, juce::Colour (0xff3a3f4a));
    nameEditor.onReturnKey = [this] { proc.setCustomName (nameEditor.getText()); };
    nameEditor.onFocusLost = [this] { proc.setCustomName (nameEditor.getText()); };
    addAndMakeVisible (nameEditor);

    fromList.onToggle = [this] (uint64_t uid, bool on) { proc.setReceiveFrom (uid, on); };
    toList.onToggle   = [this] (uint64_t uid, bool on) { proc.setSendTo (uid, on); };
    addAndMakeVisible (fromList);
    addAndMakeVisible (toList);

    // --- Mixer strips
    struct Def { Strip* s; const char* title; juce::Colour c; bool meter; bool knob; };
    for (auto d : { Def { &track, "TRACK", accent3, true, true },
                    Def { &captured, "CAPTURE", accent, true, true },
                    Def { &trkFrom, "TRK FROM", accent4, true, true },
                    Def { &send, "SEND", accent2, true, true },
                    Def { &trkTo, "TRK TO", accent4, true, true },
                    Def { &output, "OUTPUT", accent3, true, false },
                    Def { &buffer, "BUFFER", textDim, false, true } })
    {
        d.s->hasMeter = d.meter;
        d.s->hasKnob = d.knob;

        d.s->title.setText (d.title, juce::dontSendNotification);
        d.s->title.setJustificationType (juce::Justification::centred);
        d.s->title.setFont (juce::FontOptions (12.0f, juce::Font::bold));
        d.s->title.setColour (juce::Label::textColourId, d.c);
        addAndMakeVisible (d.s->title);

        if (d.meter)
        {
            addAndMakeVisible (d.s->meter);
            d.s->value.setJustificationType (juce::Justification::centred);
            d.s->value.setFont (juce::FontOptions (11.5f));
            d.s->value.setColour (juce::Label::textColourId, textDim);
            addAndMakeVisible (d.s->value);
        }

        if (d.knob)
        {
            setupKnob (d.s->knob, d.c);
            addAndMakeVisible (d.s->knob);
        }
    }

    trackAtt   = std::make_unique<SliderAttachment> (proc.apvts, "inGain", track.knob);
    captureAtt = std::make_unique<SliderAttachment> (proc.apvts, "extGain", captured.knob);
    trkFromAtt = std::make_unique<SliderAttachment> (proc.apvts, "trkFromGain", trkFrom.knob);
    sendAtt    = std::make_unique<SliderAttachment> (proc.apvts, "sendGain", send.knob);
    trkToAtt   = std::make_unique<SliderAttachment> (proc.apvts, "trkToGain", trkTo.knob);
    bufferAtt  = std::make_unique<SliderAttachment> (proc.apvts, "bufferMs", buffer.knob);

    warning.setFont (juce::FontOptions (11.5f));
    warning.setJustificationType (juce::Justification::topLeft);
    addAndMakeVisible (warning);

    refreshDevices();
    refreshPeers();

    setSize (760, 720);
    startTimerHz (30);
}

AblerouterEditor::~AblerouterEditor()
{
    stopTimer();
}

void AblerouterEditor::refreshDevices()
{
    const auto outputs = LoopbackCapture::listRenderDevices();
    const auto inputs  = LoopbackCapture::listInputDevices();
    const std::vector<RenderDeviceInfo> none;

    struct Group
    {
        juce::String heading;
        std::vector<std::pair<juce::String, juce::String>> fixed;   // label, value
        const std::vector<RenderDeviceInfo>* devices;
    };

    auto fill = [] (juce::ComboBox& box, juce::StringArray& values, const std::vector<Group>& groups,
                    const juce::String& current)
    {
        box.clear (juce::dontSendNotification);
        values.clear();
        int selected = 0;

        auto add = [&] (const juce::String& label, const juce::String& value)
        {
            values.add (value);
            box.addItem (label, values.size());
            if (value == current && selected == 0)
                selected = values.size();
        };

        for (const auto& g : groups)
        {
            if (g.heading.isNotEmpty())
                box.addSectionHeading (g.heading);

            for (const auto& [label, value] : g.fixed)
                add (label, value);

            for (const auto& d : *g.devices)
                add (juce::String (d.name.c_str()), juce::String (d.id.c_str()));
        }

        if (selected == 0)
        {
            // Saved device isn't connected right now; keep it so the session still remembers it.
            values.add (current);
            selected = values.size();
            box.addItem ("(disconnected device)", selected);
        }

        box.setSelectedId (selected, juce::dontSendNotification);
    };

    fill (captureBox, captureIds,
          { { {}, { { "Off", AblerouterProcessor::captureOff } }, &none },
            { "Output devices (what they play)", { { "Windows default output", "" } }, &outputs },
            { "Input devices (what they record)", { { "Windows default input", juce::String (LoopbackCapture::defaultInputId()) } }, &inputs } },
          proc.getCaptureDeviceId());

    fill (sendBox, sendValues,
          { { {}, { { "Off", "" } }, &none },
            { "Output devices", { { "Windows default output", AblerouterProcessor::sendDefault } }, &outputs } },
          proc.getSendDevice());

    updateWarning();
}

void AblerouterEditor::refreshPeers()
{
    const auto peers = proc.getPeers();
    fromList.setPeers (peers, true);
    toList.setPeers (peers, false);
    peerVersion = TrackBus::instance().getVersion();

    if (! nameEditor.hasKeyboardFocus (true))
        nameEditor.setText (proc.getCustomName(), juce::dontSendNotification);

    updateWarning();
}

void AblerouterEditor::updateWarning()
{
    const int blockedLinks = proc.getBlockedLinkCount();

    if (proc.sendUsesCaptureDevice())
    {
        warning.setColour (juce::Label::textColourId, warnCol);
        warning.setText ("Send and Capture use the same device: to avoid feedback, Send leaves the captured sound out "
                         "(it sends TRACK + TRK FROM only).",
                         juce::dontSendNotification);
    }
    else if (blockedLinks > 0)
    {
        warning.setColour (juce::Label::textColourId, errCol);
        warning.setText (juce::String (blockedLinks) + (blockedLinks == 1 ? " track link is" : " track links are")
                         + " blocked because they would send sound around in a loop (shown in red). Untick one side of the loop.",
                         juce::dontSendNotification);
    }
    else
    {
        warning.setColour (juce::Label::textColourId, warnCol);
        warning.setText ("Don't capture the output device Live itself plays through - that feeds Live's output back into itself.",
                         juce::dontSendNotification);
    }
}

void AblerouterEditor::updateCaptureStatus()
{
    auto& cap = proc.getCapture();
    const juce::String name (cap.getStatusText().c_str());
    juce::String text;
    auto colour = textDim;

    switch (cap.getState())
    {
        case LoopbackCapture::State::Running:
        {
            const float peak = cap.takePeak();
            const bool isOutput = cap.isSourceOutput();

            text << (isOutput ? "Output: " : "Input: ") << name << "\n"
                 << juce::String (cap.getSampleRate(), 0) << " Hz, " << cap.getChannels() << " ch  |  ";
            if (proc.streaming.load())
                text << "buffer " << juce::String (proc.fillMs.load(), 1) << " ms";
            else
                text << "waiting for sound...";
            text << "  |  dropouts " << proc.underruns.load() << "\n";

            if (peak > 0.0f)
            {
                silentTicks = 0;
                text << "source " << dbText (peak) << " dBFS";
            }
            else
            {
                ++silentTicks;
                text << "source silent";

                // Data keeps arriving but is pure digital silence for 3 s.
                if (isOutput && proc.streaming.load() && silentTicks > 30)
                {
                    text << " - this loopback gives only silence (e.g. VB-Matrix VAIO). Use its input device instead.";
                    colour = warnCol;
                }
            }
            break;
        }
        case LoopbackCapture::State::Opening: text = "Opening device..."; break;
        case LoopbackCapture::State::Error:   text = "Error: " + name; colour = errCol; break;
        case LoopbackCapture::State::Stopped:
        default:
            text = proc.getCaptureDeviceId() == AblerouterProcessor::captureOff ? "Off" : "Stopped (start audio in Live)";
            break;
    }

    captureStatus.setColour (juce::Label::textColourId, colour);
    captureStatus.setText (text, juce::dontSendNotification);
}

void AblerouterEditor::updateSendStatus()
{
    auto& r = proc.getRender();
    const juce::String name (r.getStatusText().c_str());
    juce::String text;
    auto colour = textDim;

    switch (r.getState())
    {
        case DeviceRender::State::Running:
            text << name << "\n" << juce::String (r.getDeviceRate(), 0) << " Hz, " << r.getDeviceChannels() << " ch  |  ";
            if (r.isStreaming())
                text << "buffer " << juce::String (r.getFillMs(), 1) << " ms";
            else
                text << "waiting for Live audio...";
            text << "  |  dropouts " << r.getUnderruns();
            break;
        case DeviceRender::State::Opening: text = "Opening device..."; break;
        case DeviceRender::State::Error:   text = "Error: " + name; colour = errCol; break;
        case DeviceRender::State::Off: default: text = "Off"; break;
    }

    sendStatus.setColour (juce::Label::textColourId, colour);
    sendStatus.setText (text, juce::dontSendNotification);
}

void AblerouterEditor::updateTrackStatus()
{
    const int n = proc.trkSources.load();
    juce::String text;
    text << "This plugin appears to other tracks as \"" << proc.getNodeName() << "\"  |  receiving from "
         << n << (n == 1 ? " track" : " tracks") << "  |  track-to-track delay: 1-2 audio blocks";
    trackStatus.setText (text, juce::dontSendNotification);
}

void AblerouterEditor::timerCallback()
{
    track.meter.push (AblerouterProcessor::takePeak (proc.meterTrack));
    captured.meter.push (AblerouterProcessor::takePeak (proc.meterCapture));
    trkFrom.meter.push (AblerouterProcessor::takePeak (proc.meterTrkFrom));
    send.meter.push (AblerouterProcessor::takePeak (proc.meterSend));
    trkTo.meter.push (AblerouterProcessor::takePeak (proc.meterTrkTo));
    output.meter.push (AblerouterProcessor::takePeak (proc.meterOut));

    for (auto* s : { &track, &captured, &trkFrom, &send, &trkTo, &output })
        s->value.setText (dbText (s->meter.getHold()), juce::dontSendNotification);

    if (TrackBus::instance().getVersion() != peerVersion)
        refreshPeers();

    // Status text doesn't need 30 Hz.
    if (++statusTick % 3 == 0)
    {
        updateCaptureStatus();
        updateSendStatus();
        updateTrackStatus();
    }
}

void AblerouterEditor::paint (juce::Graphics& g)
{
    g.fillAll (bg);

    g.setColour (juce::Colours::white);
    g.setFont (juce::FontOptions (18.0f, juce::Font::bold));
    g.drawText ("Ablerouter", 16, 8, 300, 26, juce::Justification::centredLeft);

    g.setColour (panel);
    for (auto r : { captureArea, sendArea, tracksArea, mixerArea })
        g.fillRoundedRectangle (r.toFloat(), 6.0f);

    auto stripe = [&g] (juce::Rectangle<int> r, juce::Colour c)
    {
        g.setColour (c);
        g.fillRect (r.getX(), r.getY() + 8, 3, 20);
    };
    stripe (captureArea, accent);
    stripe (sendArea, accent2);
    stripe (tracksArea, accent4);
}

void AblerouterEditor::resized()
{
    const int w = getWidth();
    const int pad = 10;
    const int colW = (w - 3 * pad) / 2;

    captureArea = { pad, 40, colW, 150 };
    sendArea    = { captureArea.getRight() + pad, 40, w - captureArea.getRight() - 2 * pad, 150 };
    tracksArea  = { pad, captureArea.getBottom() + 8, w - 2 * pad, 210 };
    mixerArea   = { pad, tracksArea.getBottom() + 8, w - 2 * pad, 250 };

    // Capture
    {
        auto a = captureArea.reduced (pad, 6);
        captureLabel.setBounds (a.removeFromTop (22));
        a.removeFromTop (2);
        captureBox.setBounds (a.removeFromTop (26));
        a.removeFromTop (6);
        auto row = a.removeFromTop (26);
        captureButton.setBounds (row.removeFromRight (120));
        refreshButton.setBounds (row.removeFromLeft (76));
        a.removeFromTop (6);
        captureStatus.setBounds (a);
    }

    // Send
    {
        auto a = sendArea.reduced (pad, 6);
        sendLabel.setBounds (a.removeFromTop (22));
        a.removeFromTop (2);
        sendBox.setBounds (a.removeFromTop (26));
        a.removeFromTop (6);
        sendButton.setBounds (a.removeFromTop (26).removeFromRight (120));
        a.removeFromTop (6);
        sendStatus.setBounds (a);
    }

    // Tracks
    {
        auto a = tracksArea.reduced (pad, 6);
        auto top = a.removeFromTop (24);
        nameEditor.setBounds (top.removeFromRight (200).reduced (0, 1));
        nameLabel.setBounds (top.removeFromRight (140));
        tracksLabel.setBounds (top);

        trackStatus.setBounds (a.removeFromBottom (18));
        a.removeFromTop (6);

        auto left = a.removeFromLeft ((a.getWidth() - pad) / 2);
        a.removeFromLeft (pad);
        auto right = a;

        auto layoutColumn = [] (juce::Rectangle<int> col, juce::Label& label, juce::TextButton& button, PeerList& list)
        {
            auto head = col.removeFromTop (26);
            button.setBounds (head.removeFromRight (90));
            label.setBounds (head);
            col.removeFromTop (4);
            list.setBounds (col.withTrimmedBottom (4));
        };

        layoutColumn (left, fromLabel, trkFromButton, fromList);
        layoutColumn (right, toLabel, trkToButton, toList);
    }

    // Mixer
    {
        auto a = mixerArea.reduced (pad, 8);
        const int stripW = a.getWidth() / 7;

        for (auto* s : { &track, &captured, &trkFrom, &send, &trkTo, &output, &buffer })
        {
            auto col = a.removeFromLeft (stripW);
            s->title.setBounds (col.removeFromTop (18));
            col.removeFromTop (4);

            auto meterArea = col.removeFromTop (124);
            if (s->hasMeter)
                s->meter.setBounds (meterArea.withSizeKeepingCentre (18, meterArea.getHeight()));

            auto valueArea = col.removeFromTop (16);
            if (s->hasMeter)
                s->value.setBounds (valueArea);

            col.removeFromTop (2);
            if (s->hasKnob)
            {
                if (! s->hasMeter)   // buffer: centre the knob in the strip
                    s->knob.setBounds (col.withY (s->title.getBottom() + 40).withHeight (90).reduced (4, 0));
                else
                    s->knob.setBounds (col.reduced (4, 0));
            }
        }
    }

    warning.setBounds (pad + 4, mixerArea.getBottom() + 6, w - 2 * pad - 8, getHeight() - mixerArea.getBottom() - 8);
}
