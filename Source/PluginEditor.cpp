#include "PluginEditor.h"

namespace
{
    const juce::Colour bg      (0xff1e2127);
    const juce::Colour panel   (0xff2a2e36);
    const juce::Colour accent  (0xff4fb3ff);
    const juce::Colour accent2 (0xff7ee0a1);
    const juce::Colour textDim (0xffa0a7b4);
    const juce::Colour warnCol (0xffffb454);
    const juce::Colour errCol  (0xffff6b6b);

    void setupKnob (juce::Slider& s, juce::Colour c)
    {
        s.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
        s.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 70, 18);
        s.setColour (juce::Slider::rotarySliderFillColourId, c);
        s.setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
    }

    void setupCaption (juce::Label& l)
    {
        l.setJustificationType (juce::Justification::centred);
        l.setColour (juce::Label::textColourId, textDim);
    }

    void setupHeading (juce::Label& l)
    {
        l.setColour (juce::Label::textColourId, juce::Colours::white);
        l.setFont (juce::FontOptions (14.0f, juce::Font::bold));
    }

    void setupStatus (juce::Label& l)
    {
        l.setColour (juce::Label::textColourId, textDim);
        l.setFont (juce::FontOptions (12.5f));
        l.setJustificationType (juce::Justification::topLeft);
    }
}

LoopbackMixerEditor::LoopbackMixerEditor (LoopbackMixerProcessor& p)
    : AudioProcessorEditor (&p), proc (p)
{
    setupHeading (captureLabel);
    setupHeading (sendLabel);
    addAndMakeVisible (captureLabel);
    addAndMakeVisible (sendLabel);

    addAndMakeVisible (captureBox);
    captureBox.onChange = [this]
    {
        const int index = captureBox.getSelectedId() - 1;
        if (juce::isPositiveAndBelow (index, captureIds.size()))
            proc.setCaptureDeviceId (captureIds[index]);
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

    for (auto* s : { &extGain, &inGain, &bufferMs })
    {
        setupKnob (*s, accent);
        addAndMakeVisible (*s);
    }
    setupKnob (sendGain, accent2);
    addAndMakeVisible (sendGain);

    for (auto* l : { &extLabel, &inLabel, &bufLabel, &sendGainLabel })
    {
        setupCaption (*l);
        addAndMakeVisible (*l);
    }

    addAndMakeVisible (extOn);

    extAtt   = std::make_unique<SliderAttachment> (proc.apvts, "extGain", extGain);
    inAtt    = std::make_unique<SliderAttachment> (proc.apvts, "inGain", inGain);
    bufAtt   = std::make_unique<SliderAttachment> (proc.apvts, "bufferMs", bufferMs);
    sendAtt  = std::make_unique<SliderAttachment> (proc.apvts, "sendGain", sendGain);
    extOnAtt = std::make_unique<ButtonAttachment> (proc.apvts, "extOn", extOn);

    setupStatus (captureStatus);
    setupStatus (sendStatus);
    addAndMakeVisible (captureStatus);
    addAndMakeVisible (sendStatus);

    warning.setFont (juce::FontOptions (12.0f));
    warning.setJustificationType (juce::Justification::topLeft);
    addAndMakeVisible (warning);

    refreshDevices();

    setSize (480, 500);
    startTimerHz (10);
}

LoopbackMixerEditor::~LoopbackMixerEditor()
{
    stopTimer();
}

void LoopbackMixerEditor::refreshDevices()
{
    const auto devices = LoopbackCapture::listRenderDevices();

    auto fill = [&devices] (juce::ComboBox& box, juce::StringArray& values,
                            std::initializer_list<std::pair<juce::String, juce::String>> fixed,
                            const juce::String& current)
    {
        box.clear (juce::dontSendNotification);
        values.clear();
        int selected = 0;

        for (const auto& [label, value] : fixed)
        {
            values.add (value);
            box.addItem (label, values.size());
            if (value == current)
                selected = values.size();
        }

        for (const auto& d : devices)
        {
            const juce::String id (d.id.c_str());
            values.add (id);
            box.addItem (juce::String (d.name.c_str()), values.size());
            if (id == current)
                selected = values.size();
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

    fill (captureBox, captureIds, { { "Windows default output", "" } }, proc.getCaptureDeviceId());
    fill (sendBox, sendValues,
          { { "Off", "" }, { "Windows default output", LoopbackMixerProcessor::sendDefault } },
          proc.getSendDevice());

    updateWarning();
}

void LoopbackMixerEditor::updateWarning()
{
    const auto send = proc.getSendDevice();
    const auto sendId = send == LoopbackMixerProcessor::sendDefault ? juce::String() : send;
    const bool sameDevice = send.isNotEmpty() && sendId == proc.getCaptureDeviceId();

    if (sameDevice)
    {
        warning.setColour (juce::Label::textColourId, errCol);
        warning.setText ("Send and Capture use the same device: what you send is captured back into the track "
                         "(feedback loop). Pick different devices or turn External off.",
                         juce::dontSendNotification);
    }
    else
    {
        warning.setColour (juce::Label::textColourId, warnCol);
        warning.setText ("Don't capture the device Live itself plays through - that feeds Live's output back into itself.",
                         juce::dontSendNotification);
    }
}

void LoopbackMixerEditor::timerCallback()
{
    // Capture status
    {
        auto& cap = proc.getCapture();
        const juce::String name (cap.getStatusText().c_str());
        juce::String text;

        switch (cap.getState())
        {
            case LoopbackCapture::State::Running:
                text << "Capturing: " << name << "\n"
                     << juce::String (cap.getSampleRate(), 0) << " Hz, " << cap.getChannels() << " ch  |  ";
                if (proc.streaming.load())
                    text << "buffer " << juce::String (proc.fillMs.load(), 1) << " ms";
                else
                    text << "waiting for sound...";
                text << "  |  dropouts " << proc.underruns.load();
                break;
            case LoopbackCapture::State::Opening: text = "Opening device..."; break;
            case LoopbackCapture::State::Error:   text = "Error: " + name; break;
            case LoopbackCapture::State::Stopped: default: text = "Stopped (start audio in Live)"; break;
        }

        captureStatus.setText (text, juce::dontSendNotification);
    }

    // Send status
    {
        auto& r = proc.getRender();
        const juce::String name (r.getStatusText().c_str());
        juce::String text;

        switch (r.getState())
        {
            case DeviceRender::State::Running:
                text << "Sending to: " << name << "\n"
                     << juce::String (r.getDeviceRate(), 0) << " Hz, " << r.getDeviceChannels() << " ch  |  ";
                if (r.isStreaming())
                    text << "buffer " << juce::String (r.getFillMs(), 1) << " ms";
                else
                    text << "waiting for Live audio...";
                text << "  |  dropouts " << r.getUnderruns();
                break;
            case DeviceRender::State::Opening: text = "Opening device..."; break;
            case DeviceRender::State::Error:   text = "Error: " + name; break;
            case DeviceRender::State::Off: default: text = "Off"; break;
        }

        sendStatus.setText (text, juce::dontSendNotification);
    }
}

void LoopbackMixerEditor::paint (juce::Graphics& g)
{
    g.fillAll (bg);

    g.setColour (juce::Colours::white);
    g.setFont (juce::FontOptions (18.0f, juce::Font::bold));
    g.drawText ("Loopback Mixer", 16, 8, 300, 26, juce::Justification::centredLeft);

    g.setColour (panel);
    g.fillRoundedRectangle (captureArea.toFloat(), 6.0f);
    g.fillRoundedRectangle (sendArea.toFloat(), 6.0f);

    g.setColour (accent);
    g.fillRect (captureArea.getX(), captureArea.getY() + 8, 3, 20);
    g.setColour (accent2);
    g.fillRect (sendArea.getX(), sendArea.getY() + 8, 3, 20);
}

void LoopbackMixerEditor::resized()
{
    const int w = getWidth();

    captureArea = { 10, 40, w - 20, 262 };
    sendArea    = { 10, 310, w - 20, 140 };

    // Capture section
    captureLabel.setBounds (captureArea.getX() + 10, captureArea.getY() + 6, captureArea.getWidth() - 20, 24);
    captureBox.setBounds (captureArea.getX() + 10, captureArea.getY() + 34, captureArea.getWidth() - 20 - 84, 26);
    refreshButton.setBounds (captureArea.getRight() - 10 - 76, captureArea.getY() + 34, 76, 26);

    const int knobW = 100;
    const int knobTop = captureArea.getY() + 70;
    int x = captureArea.getX() + 10;
    for (auto [s, l] : { std::pair { &extGain, &extLabel }, std::pair { &inGain, &inLabel }, std::pair { &bufferMs, &bufLabel } })
    {
        l->setBounds (x, knobTop, knobW, 18);
        s->setBounds (x, knobTop + 18, knobW, 92);
        x += knobW + 6;
    }
    extOn.setBounds (x + 4, knobTop + 50, captureArea.getRight() - x - 14, 24);

    captureStatus.setBounds (captureArea.getX() + 10, knobTop + 116, captureArea.getWidth() - 20, 40);

    // Send section
    sendLabel.setBounds (sendArea.getX() + 10, sendArea.getY() + 6, sendArea.getWidth() - 20, 24);
    sendBox.setBounds (sendArea.getX() + 10, sendArea.getY() + 34, sendArea.getWidth() - 20, 26);
    sendGainLabel.setBounds (sendArea.getX() + 10, sendArea.getY() + 64, 80, 16);
    sendGain.setBounds (sendArea.getX() + 10, sendArea.getY() + 78, 80, 60);
    sendStatus.setBounds (sendArea.getX() + 100, sendArea.getY() + 76, sendArea.getWidth() - 110, 56);

    warning.setBounds (14, sendArea.getBottom() + 8, w - 28, 40);
}
