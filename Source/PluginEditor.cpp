#include "PluginEditor.h"

namespace
{
    const juce::Colour bg      (0xff1e2127);
    const juce::Colour panel   (0xff2a2e36);
    const juce::Colour accent  (0xff4fb3ff);   // capture
    const juce::Colour accent2 (0xff7ee0a1);   // send
    const juce::Colour accent3 (0xffc7a6ff);   // track / output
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

    // 0 dBFS line and peak-hold tick.
    g.setColour (juce::Colours::white.withAlpha (0.25f));
    g.drawHorizontalLine ((int) toY (1.0f), b.getX(), b.getRight());

    if (hold > 0.0f)
    {
        g.setColour (hold >= 1.0f ? errCol : juce::Colours::white.withAlpha (0.85f));
        g.fillRect (b.getX() + 2.0f, toY (hold) - 1.0f, b.getWidth() - 4.0f, 2.0f);
    }
}

//==============================================================================
AblerouterEditor::AblerouterEditor (AblerouterProcessor& p)
    : AudioProcessorEditor (&p), proc (p)
{
    // --- Routing rows
    for (auto* l : { &captureLabel, &sendLabel })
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
    addAndMakeVisible (captureButton);
    addAndMakeVisible (sendButton);
    captureOnAtt = std::make_unique<ButtonAttachment> (proc.apvts, "extOn", captureButton);
    sendOnAtt    = std::make_unique<ButtonAttachment> (proc.apvts, "sendOn", sendButton);

    for (auto* l : { &captureStatus, &sendStatus })
    {
        setupStatus (*l);
        addAndMakeVisible (*l);
    }

    // --- Mixer strips
    struct Def { Strip* s; const char* title; juce::Colour c; bool meter; bool knob; };
    for (auto d : { Def { &track, "TRACK", accent3, true, true },
                    Def { &captured, "CAPTURE", accent, true, true },
                    Def { &send, "SEND", accent2, true, true },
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
    sendAtt    = std::make_unique<SliderAttachment> (proc.apvts, "sendGain", send.knob);
    bufferAtt  = std::make_unique<SliderAttachment> (proc.apvts, "bufferMs", buffer.knob);

    warning.setFont (juce::FontOptions (11.5f));
    warning.setJustificationType (juce::Justification::topLeft);
    addAndMakeVisible (warning);

    refreshDevices();

    setSize (560, 600);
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

void AblerouterEditor::updateWarning()
{
    const auto sendValue = proc.getSendDevice();
    const auto sendId = sendValue == AblerouterProcessor::sendDefault ? juce::String() : sendValue;
    const bool sameDevice = sendValue.isNotEmpty() && sendId == proc.getCaptureDeviceId();

    if (sameDevice)
    {
        warning.setColour (juce::Label::textColourId, errCol);
        warning.setText ("Send and Capture use the same device: what you send is captured back into the track "
                         "(feedback loop). Pick different devices or switch one of them off.",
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

            text << (isOutput ? "Output: " : "Input: ") << name << "  |  "
                 << juce::String (cap.getSampleRate(), 0) << " Hz, " << cap.getChannels() << " ch\n";
            if (proc.streaming.load())
                text << "buffer " << juce::String (proc.fillMs.load(), 1) << " ms";
            else
                text << "waiting for sound...";
            text << "  |  dropouts " << proc.underruns.load() << "  |  ";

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
                if (isOutput && proc.streaming.load() && silentTicks > 90)
                {
                    text << "\nThis device's loopback gives only silence. Some virtual drivers (e.g. VB-Matrix VAIO) "
                            "do this - pick its input device (e.g. VBMatrix Out) instead.";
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
            text << name << "  |  " << juce::String (r.getDeviceRate(), 0) << " Hz, " << r.getDeviceChannels() << " ch\n";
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

void AblerouterEditor::timerCallback()
{
    track.meter.push (AblerouterProcessor::takePeak (proc.meterTrack));
    captured.meter.push (AblerouterProcessor::takePeak (proc.meterCapture));
    send.meter.push (AblerouterProcessor::takePeak (proc.meterSend));
    output.meter.push (AblerouterProcessor::takePeak (proc.meterOut));

    for (auto* s : { &track, &captured, &send, &output })
        s->value.setText (dbText (s->meter.getHold()), juce::dontSendNotification);

    // Status text doesn't need 30 Hz.
    if (++statusTick % 3 == 0)
    {
        updateCaptureStatus();
        updateSendStatus();
    }
}

void AblerouterEditor::paint (juce::Graphics& g)
{
    g.fillAll (bg);

    g.setColour (juce::Colours::white);
    g.setFont (juce::FontOptions (18.0f, juce::Font::bold));
    g.drawText ("Ablerouter", 16, 8, 300, 26, juce::Justification::centredLeft);

    g.setColour (panel);
    for (auto r : { captureArea, sendArea, mixerArea })
        g.fillRoundedRectangle (r.toFloat(), 6.0f);

    g.setColour (accent);
    g.fillRect (captureArea.getX(), captureArea.getY() + 8, 3, 20);
    g.setColour (accent2);
    g.fillRect (sendArea.getX(), sendArea.getY() + 8, 3, 20);
}

void AblerouterEditor::resized()
{
    const int w = getWidth();
    const int pad = 10;

    captureArea = { pad, 40, w - 2 * pad, 124 };
    sendArea    = { pad, captureArea.getBottom() + 8, w - 2 * pad, 100 };
    mixerArea   = { pad, sendArea.getBottom() + 8, w - 2 * pad, 260 };

    const int toggleW = 120, refreshW = 76;

    // Capture row
    {
        auto a = captureArea.reduced (pad, 6);
        captureLabel.setBounds (a.removeFromTop (22));
        a.removeFromTop (4);
        auto row = a.removeFromTop (28);
        captureButton.setBounds (row.removeFromRight (toggleW));
        row.removeFromRight (6);
        refreshButton.setBounds (row.removeFromRight (refreshW));
        row.removeFromRight (6);
        captureBox.setBounds (row);
        a.removeFromTop (6);
        captureStatus.setBounds (a);
    }

    // Send row
    {
        auto a = sendArea.reduced (pad, 6);
        sendLabel.setBounds (a.removeFromTop (22));
        a.removeFromTop (4);
        auto row = a.removeFromTop (28);
        sendButton.setBounds (row.removeFromRight (toggleW));
        row.removeFromRight (6);
        sendBox.setBounds (row);
        a.removeFromTop (6);
        sendStatus.setBounds (a);
    }

    // Mixer strips
    {
        auto a = mixerArea.reduced (pad, 8);
        const int stripW = a.getWidth() / 5;

        for (auto* s : { &track, &captured, &send, &output, &buffer })
        {
            auto col = a.removeFromLeft (stripW);
            s->title.setBounds (col.removeFromTop (18));
            col.removeFromTop (4);

            auto meterArea = col.removeFromTop (132);
            if (s->hasMeter)
                s->meter.setBounds (meterArea.withSizeKeepingCentre (18, meterArea.getHeight()));

            auto valueArea = col.removeFromTop (16);
            if (s->hasMeter)
                s->value.setBounds (valueArea);

            col.removeFromTop (2);
            if (s->hasKnob)
            {
                if (! s->hasMeter)   // buffer: centre the knob in the strip
                    s->knob.setBounds (col.withY (s->title.getBottom() + 40).withHeight (90).reduced (6, 0));
                else
                    s->knob.setBounds (col.reduced (6, 0));
            }
        }
    }

    warning.setBounds (pad + 4, mixerArea.getBottom() + 6, w - 2 * pad - 8, getHeight() - mixerArea.getBottom() - 8);
}
