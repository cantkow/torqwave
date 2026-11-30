#include "LoadingScreen.h"
#include "BinaryData.h"
#include "BuildStamp.h"

LoadingScreen::LoadingScreen()
    : logo (torq::ImageCache::getFromMemory (BinaryData::torqwavebanner_png, BinaryData::torqwavebanner_pngSize)),
      shownAt (torq::Time::getMillisecondCounter())
{
    setOpaque (true);

    if (auto* app = torq::TorqApplication::getInstance())
        version = BuildStamp::describe (app->getApplicationVersion());

    continueButton.setTooltip ("Use the app now; what is still loading carries on behind");
    continueButton.onClick = [this] { finish(); };
    addChildComponent (continueButton);
    startTimer (250);
}

void LoadingScreen::begin (const torq::String& key, const torq::String& text, const torq::String& slowNote)
{
    if (finished)
        return;

    for (auto& s : steps)
        if (s.key == key)
        {
            s.text = text;
            s.note = slowNote;
            repaint();
            return;
        }

    steps.push_back ({ key, text, slowNote });
    repaint();
}

void LoadingScreen::end (const torq::String& key)
{
    std::erase_if (steps, [&key] (const Step& s) { return s.key == key; });
    repaint();
    finishIfDone();
}

bool LoadingScreen::isRunning (const torq::String& key) const
{
    return std::any_of (steps.begin(), steps.end(), [&key] (const Step& s) { return s.key == key; });
}

torq::String LoadingScreen::getStatus() const
{
    return steps.empty() ? torq::String() : steps.back().text;
}

torq::String LoadingScreen::getNote() const
{
    if (isOfferingContinue())
        for (auto& s : steps)
            if (s.note.isNotEmpty())
                return s.note;

    return {};
}

void LoadingScreen::timerCallback()
{
    dots = (dots + 1) % 4;

    if (! continueButton.isVisible() && ! steps.empty() && torq::Time::getMillisecondCounter() - shownAt >= (torq::uint32) continueAfterMs)
        continueButton.setVisible (true);

    repaint();
    finishIfDone();
}

void LoadingScreen::finishIfDone()
{
    if (steps.empty() && torq::Time::getMillisecondCounter() - shownAt >= (torq::uint32) shownAtLeastMs)
        finish();
}

void LoadingScreen::finish()
{
    if (finished)
        return;

    finished = true;
    steps.clear();
    stopTimer();

    if (onFinished != nullptr)
        onFinished();
}

void LoadingScreen::paint (torq::Graphics& g)
{
    // The banner's corner colour around it, and its edges faded into that, so no edge shows.
    const auto back = logo.isValid() ? logo.getPixelAt (2, 2).withAlpha (1.0f) : torq::Colour (0xff0b0a14);
    g.fillAll (back);
    auto area = getLocalBounds().reduced (16);
    auto text = area.removeFromBottom (torq::jmin (112, area.getHeight() / 3));

    if (logo.isValid())
    {
        const auto placed = torq::RectanglePlacement (torq::RectanglePlacement::centred | torq::RectanglePlacement::onlyReduceInSize)
                                .appliedTo (logo.getBounds().toFloat(), area.toFloat());
        g.drawImage (logo, placed);

        const auto fade = torq::jmin (placed.getWidth(), placed.getHeight()) * 0.12f;
        const auto edge = [&] (torq::Rectangle<float> band, torq::Point<float> solid, torq::Point<float> clear)
        {
            g.setGradientFill (torq::ColourGradient (back, solid, back.withAlpha (0.0f), clear, false));
            g.fillRect (band);
        };
        edge (placed.withWidth (fade), placed.getTopLeft(), placed.getTopLeft().translated (fade, 0));
        edge (placed.withLeft (placed.getRight() - fade), placed.getTopRight(), placed.getTopRight().translated (-fade, 0));
        edge (placed.withHeight (fade), placed.getTopLeft(), placed.getTopLeft().translated (0, fade));
        edge (placed.withTop (placed.getBottom() - fade), placed.getBottomLeft(), placed.getBottomLeft().translated (0, -fade));
    }

    g.setColour (torq::Colour (0xff2a2f36));
    g.drawRect (getLocalBounds());

    // The version in the bottom right corner, clear of the status line and Continue (a test
    // build's stamp, when it is too long for the room beside Continue, goes onto a second line).
    if (version.isNotEmpty())
    {
        g.setColour (torq::Colour (0xffaab2c2));
        g.setFont (torq::FontOptions (13.0f));
        const auto room = getLocalBounds().reduced (12, 8);
        g.drawFittedText ("Version " + version, room.withLeft (room.getCentreX() + 64), torq::Justification::bottomRight, 2, 1.0f);
    }

    if (const auto status = getStatus(); status.isNotEmpty())
    {
        g.setColour (torq::Colour (0xffc9cfdb));
        g.setFont (torq::FontOptions (14.0f));
        g.drawText (status + torq::String ("...").substring (0, dots), text.removeFromTop (22), torq::Justification::centred);
    }

    if (const auto note = getNote(); note.isNotEmpty())
    {
        g.setColour (torq::Colour (0xff8a93a6));
        g.setFont (torq::FontOptions (12.0f));
        g.drawFittedText (note, text.removeFromTop (48), torq::Justification::centredTop, 3);
    }
}

void LoadingScreen::resized()
{
    auto area = getLocalBounds().reduced (16);
    continueButton.setBounds (area.removeFromBottom (28).withSizeKeepingCentre (110, 26));
}
