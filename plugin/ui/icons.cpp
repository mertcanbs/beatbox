#include "ui/icons.h"

namespace beatbox::icons {

namespace {

// Strokes a path drawn on a 24-unit grid and maps it into r.
juce::Path stroked(const juce::Path& p, juce::Rectangle<float> r, float width) {
    juce::Path out;
    juce::PathStrokeType(width, juce::PathStrokeType::curved, juce::PathStrokeType::rounded).createStrokedPath(out, p);
    out.applyTransform(juce::AffineTransform::scale(r.getWidth() / 24, r.getHeight() / 24).translated(r.getPosition()));
    return out;
}

juce::Path mapped(juce::Path p, juce::Rectangle<float> r) {
    p.applyTransform(juce::AffineTransform::scale(r.getWidth() / 24, r.getHeight() / 24).translated(r.getPosition()));
    return p;
}

}

juce::Path play(juce::Rectangle<float> r) {
    juce::Path p;
    p.addTriangle(7, 4.5f, 7, 19.5f, 19.5f, 12);
    return mapped(p.createPathWithRoundedCorners(2.5f), r);
}

juce::Path pause(juce::Rectangle<float> r) {
    juce::Path p;
    p.addRoundedRectangle(6, 5, 4, 14, 1.5f);
    p.addRoundedRectangle(14, 5, 4, 14, 1.5f);
    return mapped(p, r);
}

juce::Path stop(juce::Rectangle<float> r) {
    juce::Path p;
    p.addRoundedRectangle(6, 6, 12, 12, 2.5f);
    return mapped(p, r);
}

juce::Path speaker(juce::Rectangle<float> r) {
    juce::Path body;
    body.startNewSubPath(3, 9.5f);
    body.lineTo(7, 9.5f);
    body.lineTo(12, 5);
    body.lineTo(12, 19);
    body.lineTo(7, 14.5f);
    body.lineTo(3, 14.5f);
    body.closeSubPath();
    body = body.createPathWithRoundedCorners(1.5f);
    juce::Path waves;
    waves.addCentredArc(12, 12, 4.5f, 4.5f, 0, 0.75f, 2.39f, true);
    waves.addCentredArc(12, 12, 8.5f, 8.5f, 0, 0.8f, 2.34f, true);
    auto out = stroked(waves, r, 2);
    out.addPath(mapped(body, r));
    return out;
}

juce::Path dragDown(juce::Rectangle<float> r) {
    juce::Path p;
    p.startNewSubPath(12, 3);
    p.lineTo(12, 14);
    p.startNewSubPath(7, 9.5f);
    p.lineTo(12, 14.5f);
    p.lineTo(17, 9.5f);
    p.startNewSubPath(4, 16);
    p.lineTo(4, 20);
    p.lineTo(20, 20);
    p.lineTo(20, 16);
    return stroked(p, r, 2.2f);
}

juce::Path dots(juce::Rectangle<float> r) {
    juce::Path p;
    for (const float x : {5.0f, 12.0f, 19.0f})
        p.addEllipse(x - 2, 10, 4, 4);
    return mapped(p, r);
}

}
