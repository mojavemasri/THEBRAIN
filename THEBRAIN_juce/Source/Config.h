#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include "BinaryData.h"

// Flat "key: value" YAML. Built-in files come from Config/, and your own can go in
// <user app data>/THEBRAIN/ (no rebuild needed).
inline std::vector<juce::StringPairArray> loadConfigs (const juce::String& suffix)
{
    auto parse = [] (const juce::String& text)
    {
        juce::StringPairArray map;
        for (auto line : juce::StringArray::fromLines (text))
        {
            line = line.upToFirstOccurrenceOf ("#", false, false);
            if (line.containsChar (':'))
                map.set (line.upToFirstOccurrenceOf (":", false, false).trim(),
                         line.fromFirstOccurrenceOf (":", false, false).trim().unquoted());
        }
        return map;
    };
    std::vector<juce::StringPairArray> found;
    for (int i = 0; i < BinaryData::namedResourceListSize; ++i)
        if (juce::String (BinaryData::originalFilenames[i]).endsWith (suffix))
        {
            int size = 0;
            auto* data = BinaryData::getNamedResource (BinaryData::namedResourceList[i], size);
            found.push_back (parse (juce::String::fromUTF8 (data, size)));
        }
    auto folder = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("THEBRAIN");
    for (auto& file : folder.findChildFiles (juce::File::findFiles, false, "*" + suffix))
        found.push_back (parse (file.loadFileAsString()));
    return found;
}
