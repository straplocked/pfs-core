/*
 * pfs_core - shared code for the Advanced plugins
 * Copyright (C) 2024-2026 Advanced plugins contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "PresetLibrary.h"
#include "ProgramChange.h"
#include <cstring>
#include <map>

namespace pfs
{

namespace
{
    const juce::Identifier kParam { "PARAM" }, kId { "id" }, kValue { "value" };
    constexpr const char* kSettingsTag = "ParameterState";
    constexpr juce::int64 kMaxFileSize = 32 * 1024 * 1024;

    bool isFinite (float v)     // plugins build with -ffast-math, which drops std::isfinite
    {
        juce::uint32 bits;
        std::memcpy (&bits, &v, sizeof (bits));
        return (bits & 0x7f800000u) != 0x7f800000u;
    }

    juce::String nameOfFormat (const juce::String& format)
    {
        return format.startsWith ("Advanced") ? "Advanced " + format.fromFirstOccurrenceOf ("Advanced", false, false) : format;
    }

    void setParam (juce::ValueTree& state, const juce::String& id, float value)
    {
        juce::ValueTree param (kParam);
        param.setProperty (kId, id, nullptr);
        param.setProperty (kValue, value, nullptr);
        state.appendChild (param, nullptr);
    }

    /** Compares as text, because a number that was in a file has become a string. */
    bool sameData (const juce::ValueTree& a, const juce::ValueTree& b)
    {
        return a.isValid() == b.isValid() && (! a.isValid() || a.toXmlString() == b.toXmlString());
    }
}

PresetLibrary::PresetLibrary (juce::AudioProcessorValueTreeState& state, Info i, std::vector<Preset> factoryPresets)
    : apvts (state), info (std::move (i)), factory (std::move (factoryPresets))
{
    rebuild();
}

PresetLibrary::~PresetLibrary() = default;

ProgramChange& PresetLibrary::offerProgramChange (const juce::String& onParameter)
{
    programChange = std::make_unique<ProgramChange> (*this, apvts, onParameter);
    return *programChange;
}

juce::File& PresetLibrary::testFolder()
{
    static juce::File folder;
    return folder;
}

juce::File PresetLibrary::getUserPresetsDirectory() const
{
    return testFolder() == juce::File() ? info.userFolder : testFolder().getChildFile (info.format).getChildFile ("User Presets");
}

//==============================================================================
void PresetLibrary::rebuild()
{
    presets = factory;
    std::vector<Preset> user;
    for (const auto& file : getUserPresetsDirectory().findChildFiles (juce::File::findFiles, false, "*.xml"))
    {
        Preset p;
        p.name = file.getFileNameWithoutExtension();
        p.category = "User";
        p.sourceFile = file;
        if (const auto xml = juce::XmlDocument::parse (file); xml != nullptr && xml->hasTagName (info.format + "Preset"))
        {
            if (const auto name = xml->getStringAttribute ("name"); name.isNotEmpty())
                p.name = name;
            if (const auto category = xml->getStringAttribute ("category"); category.isNotEmpty())
                p.category = category;
        }
        user.push_back (std::move (p));
    }
    std::sort (user.begin(), user.end(), [] (const Preset& a, const Preset& b)
    {
        const int order = a.name.compareNatural (b.name);
        return order != 0 ? order < 0 : a.sourceFile < b.sourceFile;
    });
    presets.insert (presets.end(), user.begin(), user.end());
}

void PresetLibrary::rescanUserPresets()
{
    rebuild();
    notifyListeners();
}

std::vector<juce::String> PresetLibrary::getCategories() const
{
    std::vector<juce::String> categories;
    for (const auto& p : presets)
        if (std::find (categories.begin(), categories.end(), p.category) == categories.end())
            categories.push_back (p.category);
    return categories;
}

std::vector<int> PresetLibrary::getDisplayOrder() const
{
    std::vector<int> order;
    auto categories = getCategories();
    std::stable_partition (categories.begin(), categories.end(), [] (const juce::String& c) { return c == "User"; });
    for (const bool wantsFactory : { false, true })
        for (const auto& category : categories)
            for (size_t i = 0; i < presets.size(); ++i)
                if (presets[i].isFactory == wantsFactory && presets[i].category == category)
                    order.push_back ((int) i);
    return order;
}

int PresetLibrary::findUserPreset (const juce::String& name) const
{
    for (size_t i = 0; i < presets.size(); ++i)
        if (! presets[i].isFactory && presets[i].name.equalsIgnoreCase (name))
            return (int) i;
    return -1;
}

int PresetLibrary::getNumUserPresets() const { return (int) (presets.size() - factory.size()); }

//==============================================================================
std::vector<float> PresetLibrary::readSound() const
{
    std::vector<float> values;
    for (auto* parameter : apvts.processor.getParameters())
        if (const auto* p = dynamic_cast<juce::RangedAudioParameter*> (parameter))
            values.push_back (isGlobal (p->getParameterID()) || isMonitoring (p->getParameterID()) ? 0.0f : p->getValue());
    return values;
}

void PresetLibrary::select (int index)
{
    Selection s;
    if (juce::isPositiveAndBelow (index, (int) presets.size()))
    {
        s.name = presets[(size_t) index].name;
        s.isFactory = presets[(size_t) index].isFactory;
        s.sound = readSound();
        s.soundData = soundDataIn (apvts.state);
    }
    const juce::ScopedLock lock (selectionLock);
    selection = std::move (s);
}

int PresetLibrary::getCurrentPresetIndex() const
{
    const juce::ScopedLock lock (selectionLock);
    if (selection.name.isNotEmpty())
        for (size_t i = 0; i < presets.size(); ++i)
            if (presets[i].isFactory == selection.isFactory && presets[i].name == selection.name)
                return (int) i;
    return -1;
}

juce::String PresetLibrary::getCurrentPresetName() const
{
    const juce::ScopedLock lock (selectionLock);
    return selection.name.isEmpty() ? "Init" : selection.name;
}

bool PresetLibrary::isModified() const
{
    const auto now = readSound();
    const juce::ScopedLock lock (selectionLock);
    if (selection.name.isEmpty())
        return false;
    if (selection.modified || now.size() != selection.sound.size() || ! sameData (soundDataIn (apvts.state), selection.soundData))
        return true;
    for (size_t i = 0; i < now.size(); ++i)
        if (std::abs (now[i] - selection.sound[i]) > 1.0e-5f)
            return true;
    return false;
}

void PresetLibrary::writeSelection (juce::ValueTree& state) const
{
    const bool modified = isModified();
    const juce::ScopedLock lock (selectionLock);
    juce::ValueTree tree ("CurrentPreset");
    tree.setProperty ("name", selection.name, nullptr);
    tree.setProperty ("factory", selection.isFactory, nullptr);
    tree.setProperty ("modified", modified, nullptr);
    state.removeChild (state.getChildWithName (tree.getType()), nullptr);
    if (selection.name.isNotEmpty())
        state.appendChild (tree, nullptr);
    if (programChange != nullptr)
        programChange->writeState (state);
}

void PresetLibrary::readSelection (const juce::ValueTree& state)
{
    if (programChange != nullptr)
        programChange->readState (state);
    const auto tree = state.getChildWithName ("CurrentPreset");
    Selection s;
    s.name = tree.getProperty ("name").toString();
    s.isFactory = tree.getProperty ("factory", false);
    s.modified = tree.getProperty ("modified", false);
    s.sound = readSound();
    s.soundData = soundDataIn (apvts.state);
    const juce::ScopedLock lock (selectionLock);
    selection = std::move (s);
}

//==============================================================================
juce::ValueTree PresetLibrary::makeState() const
{
    juce::ValueTree state (apvts.state.getType());
    if (info.versionProperty.isValid())
        state.setProperty (info.versionProperty, info.version, nullptr);
    return state;
}

/** A copy of the sound data, or how it is in a fresh plugin. Not valid if this plugin has none. */
juce::ValueTree PresetLibrary::soundDataIn (const juce::ValueTree& state) const
{
    const auto fresh = getDefaultSoundData();
    const auto stored = fresh.isValid() ? state.getChildWithName (fresh.getType()) : juce::ValueTree();
    return stored.isValid() ? stored.createCopy() : fresh;
}

juce::ValueTree PresetLibrary::captureState() const
{
    auto state = makeState();
    for (auto* parameter : apvts.processor.getParameters())
        if (const auto* p = dynamic_cast<juce::RangedAudioParameter*> (parameter))
            setParam (state, p->getParameterID(), p->convertFrom0to1 (p->getValue()));
    if (const auto data = soundDataIn (apvts.state); data.isValid())
        state.appendChild (data, nullptr);
    return state;
}

juce::ValueTree PresetLibrary::factoryState (const Preset& preset) const
{
    auto state = makeState();
    for (const auto& [id, value] : preset.values)
    {
        jassert (apvts.getParameter (id) != nullptr);
        setParam (state, id, value);
    }
    return state;
}

/** Up to date and ready for applyState(). Not valid if the file is gone or broken. */
juce::ValueTree PresetLibrary::stateOf (const Preset& preset) const
{
    if (preset.isFactory)
        return factoryState (preset);
    const auto xml = juce::XmlDocument::parse (preset.sourceFile);
    return xml != nullptr ? fromXml (*xml) : juce::ValueTree();
}

bool PresetLibrary::isUsable (const juce::ValueTree& state) const
{
    for (const auto& child : state)
        if (child.hasType (kParam) && child.hasProperty (kValue) && apvts.getParameter (child.getProperty (kId).toString()) != nullptr)
            return true;
    return false;
}

bool PresetLibrary::applyState (const juce::ValueTree& state, bool withGlobals)
{
    std::map<juce::String, float> named;
    for (const auto& child : state)
        if (child.hasType (kParam) && child.hasProperty (kValue))
            if (const auto value = (float) child.getProperty (kValue); isFinite (value))
                named[child.getProperty (kId).toString()] = value;

    for (auto* parameter : apvts.processor.getParameters())
    {
        auto* p = dynamic_cast<juce::RangedAudioParameter*> (parameter);
        if (p == nullptr)
            continue;
        const auto id = p->getParameterID();
        if (! withGlobals && isGlobal (id))
            continue;

        const auto found = isMonitoring (id) ? named.end() : named.find (id);
        if (found == named.end() && keepsUnlessNamed (id))
            continue;
        const float target = found != named.end() ? p->convertTo0to1 (found->second) : p->getDefaultValue();
        if (juce::exactlyEqual (p->getValue(), target))
            continue;

        // Gesture so hosts in automation-write/touch mode record the change
        p->beginChangeGesture();
        p->setValueNotifyingHost (target);
        p->endChangeGesture();
    }

    if (const auto data = soundDataIn (state); data.isValid())
        if (auto current = apvts.state.getOrCreateChildWithName (data.getType(), nullptr); ! sameData (current, data))
            current.copyPropertiesAndChildrenFrom (data, nullptr);
    return true;
}

void PresetLibrary::asOneStep (const std::function<void()>& change)
{
    if (undoableChange)
        undoableChange (change);
    else
        change();
}

void PresetLibrary::applyPreset (int index)
{
    if (! juce::isPositiveAndBelow (index, (int) presets.size()))
        return;
    const auto state = stateOf (presets[(size_t) index]);
    if (! state.isValid())
        return;
    asOneStep ([&] { applyState (state, false); });
    select (index);
    notifyListeners();
}

void PresetLibrary::applyInit()
{
    asOneStep ([&] { applyState (makeState(), false); });
    select (-1);
    notifyListeners();
}

void PresetLibrary::step (int direction)
{
    const auto order = getDisplayOrder();
    if (order.empty())
        return;
    const auto here = std::find (order.begin(), order.end(), getCurrentPresetIndex());
    const int size = (int) order.size();
    const int position = here != order.end() ? (int) (here - order.begin()) + direction : direction > 0 ? 0 : size - 1;
    applyPreset (order[(size_t) ((position + size) % size)]);
}

//==============================================================================
std::unique_ptr<juce::XmlElement> PresetLibrary::toXml (const Shared& preset) const
{
    auto xml = std::make_unique<juce::XmlElement> (info.format + "Preset");
    xml->setAttribute ("name", preset.name);
    xml->setAttribute ("category", preset.category.isEmpty() ? "User" : preset.category);
    auto settings = preset.state.createXml();
    settings->setTagName (kSettingsTag);
    xml->addChildElement (settings.release());
    return xml;
}

/** The oldest files hold the bare state, without the element around it. */
juce::ValueTree PresetLibrary::fromXml (const juce::XmlElement& xml) const
{
    const auto* settings = xml.hasTagName (info.format + "Preset") ? xml.getChildByName (kSettingsTag) : &xml;
    if (settings == nullptr || ! (settings->hasTagName (kSettingsTag) || settings->hasTagName (apvts.state.getType())))
        return {};
    // The right type also when the file calls it by another name
    auto copy = *settings;
    copy.setTagName (apvts.state.getType());
    auto state = juce::ValueTree::fromXml (copy);
    if (! isUsable (state))
        return {};
    bringUpToDate (state);
    return state;
}

void PresetLibrary::bringUpToDate (juce::ValueTree& state) const
{
    upgrade (state);
    const auto data = getDefaultSoundData();
    for (int i = state.getNumChildren(); --i >= 0;)
        if (const auto child = state.getChild (i); ! child.hasType (kParam) && ! (data.isValid() && child.hasType (data.getType())))
            state.removeChild (i, nullptr);
}

bool PresetLibrary::writePreset (const Shared& preset, const juce::File& file) const
{
    return file.getParentDirectory().createDirectory().wasOk() && toXml (preset)->writeTo (file);
}

juce::File PresetLibrary::fileForNewPreset (const juce::String& name) const
{
    auto safe = juce::File::createLegalFileName (name).trim().trimCharactersAtStart (".");
    return getUserPresetsDirectory().getNonexistentChildFile (safe.isEmpty() ? "Preset" : safe, ".xml", true);
}

bool PresetLibrary::saveCurrentAsPreset (const juce::String& wantedName, const juce::String& category)
{
    const auto name = wantedName.trim();
    if (name.isEmpty())
        return false;
    rebuild();      // another instance may have saved one in the meantime
    const int existing = findUserPreset (name);
    const auto file = existing >= 0 ? presets[(size_t) existing].sourceFile : fileForNewPreset (name);
    if (! writePreset ({ name, category.trim(), captureState() }, file))
        return false;
    rebuild();
    select (findUserPreset (name));
    notifyListeners();
    return true;
}

bool PresetLibrary::renameUserPreset (int index, const juce::String& wantedName, const juce::String& category)
{
    const auto name = wantedName.trim();
    if (name.isEmpty() || ! juce::isPositiveAndBelow (index, (int) presets.size()) || presets[(size_t) index].isFactory)
        return false;
    if (const int other = findUserPreset (name); other >= 0 && other != index)
        return false;

    const auto old = presets[(size_t) index];
    const auto state = stateOf (old);
    if (! state.isValid())
        return false;
    const auto file = old.name == name ? old.sourceFile : fileForNewPreset (name);
    if (! writePreset ({ name, category.trim(), state }, file))
        return false;
    if (file != old.sourceFile)
        old.sourceFile.deleteFile();
    {
        const juce::ScopedLock lock (selectionLock);
        if (! selection.isFactory && selection.name == old.name)
            selection.name = name;
    }
    rebuild();
    notifyListeners();
    return true;
}

bool PresetLibrary::deleteUserPreset (int index)
{
    if (! juce::isPositiveAndBelow (index, (int) presets.size()) || presets[(size_t) index].isFactory)
        return false;
    const auto file = presets[(size_t) index].sourceFile;
    const bool inTrash = testFolder() == juce::File() && file.moveToTrash();
    if (! inTrash && ! file.deleteFile())
        return false;
    if (index == getCurrentPresetIndex())
        select (-1);
    rebuild();
    notifyListeners();
    return true;
}

//==============================================================================
juce::var PresetLibrary::toJson (const Shared& preset) const
{
    auto* parameters = new juce::DynamicObject();
    for (const auto& child : preset.state)
        if (const auto id = child.getProperty (kId).toString(); juce::Identifier::isValidIdentifier (id))
            parameters->setProperty (id, (double) child.getProperty (kValue));

    auto* object = new juce::DynamicObject();
    object->setProperty ("format", info.format);
    object->setProperty ("version", info.versionProperty.isValid() ? (int) preset.state.getProperty (info.versionProperty, 1) : 1);
    object->setProperty ("name", preset.name);
    object->setProperty ("category", preset.category);
    object->setProperty ("parameters", juce::var (parameters));
    if (const auto data = soundDataIn (preset.state); data.isValid())
        object->setProperty ("data", data.toXmlString (juce::XmlElement::TextFormat().singleLine().withoutHeader()));
    return juce::var (object);
}

bool PresetLibrary::writeJson (const std::vector<Shared>& shared, const juce::File& file) const
{
    if (shared.empty())
        return false;
    if (shared.size() == 1)
        return file.replaceWithText (juce::JSON::toString (toJson (shared.front())));

    juce::Array<juce::var> list;
    for (const auto& preset : shared)
        list.add (toJson (preset));
    auto* bank = new juce::DynamicObject();
    bank->setProperty ("format", info.format);
    bank->setProperty ("presets", list);
    return file.replaceWithText (juce::JSON::toString (juce::var (bank)));
}

bool PresetLibrary::exportPresets (const std::vector<int>& indices, const juce::File& file) const
{
    std::vector<Shared> shared;
    for (const int i : indices)
    {
        if (! juce::isPositiveAndBelow (i, (int) presets.size()))
            return false;
        const auto& preset = presets[(size_t) i];
        const auto state = stateOf (preset);
        if (! state.isValid())
            return false;
        shared.push_back ({ preset.name, preset.category, state });
    }
    return writeJson (shared, file);
}

bool PresetLibrary::exportAllUserPresets (const juce::File& file) const
{
    std::vector<int> indices;
    for (size_t i = factory.size(); i < presets.size(); ++i)
        if (stateOf (presets[i]).isValid())     // one broken file must not block the rest
            indices.push_back ((int) i);
    return exportPresets (indices, file);
}

bool PresetLibrary::exportCurrentSettings (const juce::String& name, const juce::File& file) const
{
    return writeJson ({ { name, "User", captureState() } }, file);
}

/** One preset, or a bank of them. False if there is nothing to use in it. */
bool PresetLibrary::readJson (const juce::var& json, const juce::String& fallbackName, std::vector<Shared>& out) const
{
    if (const auto* list = json["presets"].getArray())
    {
        bool any = false;
        for (const auto& item : *list)
            any = (! item.hasProperty ("presets") && readJson (item, fallbackName, out)) || any;
        return any;
    }

    juce::ValueTree state;
    if (const auto text = json["state"].toString(); text.isNotEmpty())      // early Advanced MB files
    {
        if (const auto xml = juce::XmlDocument::parse (text))
            state = fromXml (*xml);
    }
    else if (json["format"].toString() == info.format)
    {
        if (const auto* parameters = json["parameters"].getDynamicObject())
        {
            state = juce::ValueTree (apvts.state.getType());
            if (info.versionProperty.isValid())
                state.setProperty (info.versionProperty, (int) json["version"], nullptr);
            for (const auto& p : parameters->getProperties())
                setParam (state, p.name.toString(), (float) (double) p.value);
            if (const auto data = juce::ValueTree::fromXml (json["data"].toString()); data.isValid())
                state.appendChild (data, nullptr);
            if (isUsable (state))
                bringUpToDate (state);
            else
                state = {};
        }
    }
    if (! state.isValid())
        return false;
    const auto name = json["name"].toString().trim();
    out.push_back ({ name.isEmpty() ? fallbackName : name, json["category"].toString().trim(), state });
    return true;
}

bool PresetLibrary::sameSound (const juce::ValueTree& a, const juce::ValueTree& b) const
{
    for (auto* parameter : apvts.processor.getParameters())
    {
        const auto* p = dynamic_cast<juce::RangedAudioParameter*> (parameter);
        if (p == nullptr || isGlobal (p->getParameterID()) || isMonitoring (p->getParameterID()))
            continue;
        const auto read = [&] (const juce::ValueTree& state)
        {
            const auto child = state.getChildWithProperty (kId, p->getParameterID());
            return child.hasProperty (kValue) ? p->convertTo0to1 ((float) child.getProperty (kValue)) : p->getDefaultValue();
        };
        if (std::abs (read (a) - read (b)) > 1.0e-4f)
            return false;
    }
    return sameData (soundDataIn (a), soundDataIn (b));
}

bool PresetLibrary::canImport (const juce::StringArray& paths)
{
    for (const auto& path : paths)
        if (const juce::File file (path); file.hasFileExtension ("json;xml") || file.isDirectory())
            return true;
    return false;
}

PresetLibrary::ImportResult PresetLibrary::importFiles (const juce::Array<juce::File>& chosen)
{
    juce::Array<juce::File> files;
    for (const auto& file : chosen)
    {
        if (file.isDirectory())
            files.addArray (file.findChildFiles (juce::File::findFiles, true, "*.json;*.xml"));
        else
            files.add (file);
    }

    ImportResult result;
    if (files.isEmpty())
        result.problems.add ("There are no preset files in there.");

    std::vector<Shared> found;
    for (const auto& file : files)
    {
        const auto name = file.getFileNameWithoutExtension();
        const auto quoted = file.getFileName().quoted();
        if (! file.existsAsFile() || file.getSize() > kMaxFileSize)
        {
            result.problems.add (quoted + " could not be read.");
            continue;
        }

        const auto text = file.loadFileAsString();
        juce::String format;
        bool used = false;
        if (const auto xml = juce::XmlDocument::parse (text))
        {
            const auto tag = xml->getTagName();
            format = tag.endsWith ("Preset") ? tag.dropLastCharacters (6) : tag.endsWith ("State") ? tag.dropLastCharacters (5) : juce::String();
            if (const auto state = fromXml (*xml); state.isValid())
            {
                const auto ownName = xml->getStringAttribute ("name").trim();
                found.push_back ({ ownName.isEmpty() ? name : ownName, xml->getStringAttribute ("category").trim(), state });
                used = true;
            }
        }
        else if (const auto json = juce::JSON::parse (text); json.isObject())
        {
            format = json["format"].toString();
            used = readJson (json, name, found);
        }

        if (! used)
            result.problems.add (format.startsWith ("Advanced") && format != info.format
                                     ? quoted + " belongs to " + nameOfFormat (format) + ", not to " + info.productName + "."
                                     : quoted + " is not an " + info.productName + " preset.");
    }

    rebuild();
    for (auto& preset : found)
    {
        auto name = preset.name;
        bool known = false;
        for (int n = 2;; ++n)
        {
            const int existing = findUserPreset (name);
            if (existing < 0)
                break;
            if (sameSound (stateOf (presets[(size_t) existing]), preset.state))
            {
                known = true;
                break;
            }
            name = preset.name + " " + juce::String (n);
        }
        if (known)
        {
            ++result.alreadyThere;
            continue;
        }

        preset.name = name;
        const auto file = fileForNewPreset (name);
        if (! writePreset (preset, file))
        {
            result.problems.add (name.quoted() + " could not be saved in the preset folder.");
            continue;
        }
        result.added.add (name);
        presets.push_back ({ name, preset.category, {}, false, file, {} });
    }
    rebuild();
    notifyListeners();
    return result;
}

juce::String PresetLibrary::ImportResult::describe() const
{
    juce::StringArray parts;
    if (added.size() == 1)
        parts.add ("Added " + added[0].quoted() + " to your presets.");
    else if (added.size() > 1)
        parts.add ("Added " + juce::String (added.size()) + " presets to yours.");
    if (alreadyThere > 0)
        parts.add (alreadyThere == 1 ? "You already had one of them." : "You already had " + juce::String (alreadyThere) + " of them.");
    if (added.isEmpty() && alreadyThere == 1 && problems.isEmpty())
        return "You already have this preset.";
    constexpr int kShown = 3;
    for (int i = 0; i < juce::jmin (kShown, problems.size()); ++i)
        parts.add (problems[i]);
    if (problems.size() > kShown)
        parts.add (juce::String (problems.size() - kShown) + " more files could not be used.");
    return parts.joinIntoString (" ");
}

//==============================================================================
void PresetLibrary::copySettings() const
{
    juce::SystemClipboard::copyTextToClipboard (toXml ({ "Copied settings", "User", captureState() })->toString());
}

bool PresetLibrary::pasteSettings()
{
    const auto xml = juce::XmlDocument::parse (juce::SystemClipboard::getTextFromClipboard());
    const auto state = xml != nullptr ? fromXml (*xml) : juce::ValueTree();
    if (! state.isValid())
        return false;
    asOneStep ([&] { applyState (state, false); });
    return true;
}

juce::String PresetLibrary::toClipboardText (const Values& values) const
{
    auto state = makeState();
    for (const auto& [id, value] : values)
        setParam (state, id, value);
    return toXml ({ "Copied settings", "User", state })->toString();
}

PresetLibrary::Values PresetLibrary::fromClipboardText (const juce::String& text) const
{
    const auto xml = juce::XmlDocument::parse (text);
    const auto state = xml != nullptr ? fromXml (*xml) : juce::ValueTree();
    Values values;
    if (! state.isValid())
        return values;
    for (auto* parameter : apvts.processor.getParameters())
    {
        const auto* p = dynamic_cast<juce::RangedAudioParameter*> (parameter);
        if (p == nullptr || isGlobal (p->getParameterID()))
            continue;
        const auto child = state.getChildWithProperty (kId, p->getParameterID());
        const bool named = child.hasProperty (kValue) && ! isMonitoring (p->getParameterID());
        if (named || ! keepsUnlessNamed (p->getParameterID()))
            values.emplace_back (p->getParameterID(), named ? (float) child.getProperty (kValue) : p->convertFrom0to1 (p->getDefaultValue()));
    }
    return values;
}

void PresetLibrary::applyValues (const Values& values)
{
    auto state = makeState();
    for (const auto& [id, value] : values)
        setParam (state, id, value);
    asOneStep ([&] { applyState (state, false); });
}

juce::File PresetLibrary::getUserDefaultFile() const { return getUserPresetsDirectory().getSiblingFile ("Default Settings.xml"); }
bool PresetLibrary::saveUserDefault() const          { return writePreset ({ "Default", "User", captureState() }, getUserDefaultFile()); }
void PresetLibrary::clearUserDefault() const         { getUserDefaultFile().deleteFile(); }
bool PresetLibrary::hasUserDefault() const           { return getUserDefaultFile().existsAsFile(); }

void PresetLibrary::applyUserDefault()
{
    if (! hasUserDefault())
        return;
    if (const auto xml = juce::XmlDocument::parse (getUserDefaultFile()))
        if (const auto state = fromXml (*xml); state.isValid())
            asOneStep ([&] { applyState (state, userDefaultIncludesGlobals()); });
}

} // namespace pfs
