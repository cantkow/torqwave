#pragma once

#include "SequenceKit.h"

/** The Sequence Library: a folder of sequences (.tqseq) and kits (.tqkit), its first two levels
    the fixed roles and their sub-roles (Drums > Hats & Tops), and below them the user's own
    folders. The files are plain, so they can be moved, copied and shared in the Finder; where a
    file is says its role. A sequence's rating, favourite mark and the time it was added are kept
    in its own file, so they go wherever the file goes. */
class SequenceLibrary
{
public:
    struct Role
    {
        torq::String name;
        torq::StringArray subRoles;
    };

    /** The roles, in the order shown: Drums, Bass, Harmony, Pads, Arps, Melody, SFX, Kits, Inbox. */
    static const std::vector<Role>& roles();

    /** The folder chosen in Settings (setChosenFolder), or with none the standard one. */
    static torq::File defaultFolder();

    /** ~/Music/Torqwave/Sequences. */
    static torq::File standardFolder();

    /** The folder defaultFolder gives from now on (none: the standard one), as Settings sets it. */
    static void setChosenFolder (const torq::File&);

    /** Factory presets: sequences and kits that ship inside the app, read-only, shown in the
        library under Presets. They are unpacked from the app into a folder of their own, one for
        each set of presets the app has shipped, so a later version replaces them without
        touching the user's library. Their ratings and favourite marks are kept beside them, in
        factoryRatingsFile, not in their files. */
    static constexpr const char* factoryName = "Presets";
    static torq::File factoryFolder();
    static void setFactoryFolder (const torq::File&);   // for tests; none goes back to the app's own
    static bool isFactory (const torq::File&);
    static torq::File factoryRatingsFile();

    /** Unpacks a zip of presets into `into` when they aren't there yet, their files made
        read-only, and removes any other set beside it. Returns an error, or empty. */
    static torq::String unpackPresets (const void* zip, size_t size, const torq::File& into);

    /** Unpacks the presets the app ships into factoryFolder when needed. Returns an error, or empty. */
    static torq::String unpackFactoryPresets();

    explicit SequenceLibrary (torq::File folder = defaultFolder());

    const torq::File& getFolder() const noexcept   { return folder; }

    /** Makes the role and sub-role folders that are missing. False if the library's folder can't be made. */
    bool makeFolders() const;

    /** The folder for a role and sub-role (the role's own folder with no sub-role, Inbox for an unknown role). */
    torq::File folderFor (const torq::String& role, const torq::String& subRole) const;

    /** A file for a new sequence (or with that extension, a kit) of this name there, not one
        already used ("Name 2" and on). */
    torq::File newFileFor (const torq::String& role, const torq::String& subRole, const torq::String& name) const;
    static torq::File newFileIn (const torq::File& dir, const torq::String& name, const char* extension = SequenceFile::extension);

    /** Returns the display name for a newly chosen file: keeps `requestedName` when no numeric
        suffix was needed, or appends/updates the suffix from `chosenFile` so repeated saves show
        distinct names in the library UI ("Name 2", "Name 3", ...). */
    static torq::String syncedDisplayName (const torq::String& requestedName, const torq::File& chosenFile);

    /** Every folder, as the folders from the library down to it: each role, then its sub-roles in
        their order, then the user's folders on disk (by name) below them, each after its parent.
        Folders not under a role are left out. */
    std::vector<torq::StringArray> folders() const;

    /** The folders as the dialogs list them, "Drums > Hats & Tops > My Hats", the Inbox first. */
    torq::StringArray folderNames() const;

    /** A folder's path from such a name, and back. */
    static torq::StringArray pathOf (const torq::String& folderName);
    static torq::String nameOf (const torq::StringArray& path);

    /** The folder at a path (the Inbox when its first part is not a role). */
    torq::File folderAt (const torq::StringArray& path) const;

    /** Sets a sequence's role and sub-role to those of the folder at a path (the Inbox when it is not under a role). */
    static void setRoleFrom (SequenceFile::Sequence&, const torq::StringArray& path);

    /** Whether a path is one of the fixed roles or sub-roles, which can't be renamed or removed. */
    static bool isFixed (const torq::StringArray& path);

    /** Moves (or with copy, copies) a sequence file into the folder at `path`, its role and
        sub-role set to that folder's, under a name not used there ("Name 2" and on); a kit goes
        as it is. Everything else in the file is kept as it was. Returns the new file, or none
        with an error. A file already there stays as it is. */
    torq::File moveInto (const torq::File& sequence, const torq::StringArray& path, bool copy, torq::String& error) const;

    /** Makes a folder of this name in the folder at `parent`. Returns an error, or empty. */
    torq::String makeFolder (const torq::StringArray& parent, const torq::String& name) const;

    struct Entry
    {
        torq::File file;
        torq::String name, key;
        torq::StringArray path;    // the folders from the library down to it: role, sub-role, the user's
        torq::StringArray tags;
        double bars = 0.0;
        bool hasInstrument = false;   // its voice starts with an instrument plug-in (a kit: any part's)
        bool isKit = false;
        int parts = 0;                // a kit's
        int rating = 0;               // 0 to 5
        bool favourite = false;
        torq::int64 added = 0;        // ms since 1970
        bool factory = false;         // a factory preset
        torq::String style;           // "Techno/Dark", or empty
        torq::String description;     // its note: one line on what it does
        int energy = 0;               // 1 to 5, or 0
        torq::StringArray character;  // poles of the character pairs
        double tempo = 0.0;           // as written (a kit: its first part's)
    };

    /** Every sequence and kit under the folder, sorted by path and then name. Files that are
        not sequences or kits are skipped. */
    std::vector<Entry> scan() const;

    /** Whether an entry matches a search: every word in its name, key, tags, folders, style or description. */
    static bool matches (const Entry&, const torq::String& search);

    /** How the panel orders the sequences in each folder. */
    enum class Sort { name, bars, rating, newest, tempo, key, energy };
    static torq::StringArray sortNames();   // in Sort's order: "Name", "Bars", "Rating", "Newest", "Tempo", "Key", "Energy"

    /** Orders entries by path, then within a folder by name (A to Z), bars (fewest first),
        rating (highest first), newest (the latest added first), tempo (slowest first), key (by
        its root from C, then its scale; none last) or energy (lowest first; none last), then by
        name. With `nearEnergy` (1 to 5), the energies nearest it come first instead. */
    static void sort (std::vector<Entry>&, Sort, int nearEnergy = 0);

    /** How the panel groups them: in their folders (by role), by style, by key or by energy. */
    enum class Group { role, style, key, energy };
    static torq::StringArray groupNames();   // in Group's order: "Role", "Style", "Key", "Energy"

    /** The folders an entry shows in when grouped: by role its own folders; otherwise the
        style ("Techno › Dark", "No Style"), key ("A minor", "No Key") or energy ("Energy 4",
        "No Energy") and then its role. */
    static torq::StringArray groupPath (const Entry&, Group);

    /** What the panel narrows the library to. Empty: everything. */
    struct Filters
    {
        enum class Source { both, presets, mine };

        torq::String search, style, key, role;   // a style "Techno/Dark" or a genre "Techno"; a key as written; a role
        int energy = 0;                          // 1 to 5, or any
        int bars = 0;                            // 1, 2, 4, 8, or any
        torq::StringArray character;             // every one of these poles
        Source source = Source::both;
        bool favourites = false, fitsSession = false;
        int nearEnergy = 0;                      // Similar: the energies nearest this first

        bool isEmpty() const;
        bool operator== (const Filters&) const;
        std::unique_ptr<torq::XmlElement> toXml() const;
        static Filters fromXml (const torq::XmlElement&);

        /** What it narrows to, in words ("Techno › Dark · Energy 4 · Presets"), or empty. */
        torq::String describe() const;
    };

    /** Whether an entry passes the filters (with the session's key for Fits the Session). */
    static bool passes (const Entry&, const Filters&, const torq::String& sessionKey);

    /** The styles the entries carry, sorted ("Floor/Dark Floor", "Machine/Machine Pulse"). */
    static torq::StringArray stylesIn (const std::vector<Entry>&);

    /** The keys they carry, as each names itself, from C ("A minor"). */
    static torq::StringArray keysIn (const std::vector<Entry>&);

    /** Similar: the same role, style and key, nearest energy first. */
    static Filters similarTo (const Entry&);

    /** Saved searches, by name, in the order saved, kept in searchesFile. */
    static torq::File searchesFile();
    static void setSearchesFile (const torq::File&);   // for tests; none goes back to the app's own
    static std::vector<std::pair<torq::String, Filters>> savedSearches();
    static torq::String saveSearch (const torq::String& name, const Filters&);   // replaces one of that name; an error, or empty
    static torq::String removeSearch (const torq::String& name);

    /** Whether a drop moves a sequence into the session's key (SequenceFile::transposedTo); off by default. */
    static bool transposesDrops();
    static void setTransposesDrops (bool);

    /** What Sequence Properties sets on a sequence or kit (a kit's energy and character are left alone). */
    struct Properties
    {
        torq::String style, key, description;
        int energy = 0;
        torq::StringArray character, tags;
    };

    static Properties propertiesOf (const Entry&);

    /** Writes them into the file, everything else as it was. Refused for a factory preset. Returns an error, or empty. */
    static torq::String setProperties (const torq::File&, const Properties&);

    /** Whether an entry fits a session in this key: its key is the same (the same root and
        scale, however written: "Am" is "A minor"), or it has no key (drums, effects). Everything
        fits a session with no key. */
    static bool fitsKey (const Entry&, const torq::String& sessionKey);

    /** Sets a sequence's or kit's rating (0 to 5) or favourite mark in its file, everything else
        in it as it was (a factory preset's in factoryRatingsFile). Returns an error, or empty. */
    static torq::String setRating (const torq::File&, int rating);
    static torq::String setFavourite (const torq::File&, bool favourite);

    /** Renames a sequence or kit: its name inside and its file's. Returns the new file, or none
        with an error (a clash with another file there, or one that can't be written). */
    static torq::File rename (const torq::File&, const torq::String& name, torq::String& error);

    /** Saves a kit of these sequence files, named `name`, in the Kits folder under a name not
        used there. Returns the kit's file, or none with an error. */
    torq::File saveKit (const torq::String& name, const torq::Array<torq::File>& sequences, torq::String& error) const;

    /** Every sequence (not kit) file in a folder and the folders below it, by path and name. */
    torq::Array<torq::File> sequencesIn (const torq::StringArray& path) const;

    /** Imports Standard MIDI Files into the folder at `path`: each track with notes becomes a
        sequence there (SequenceMidi::read), playing on `voice` (null: on the instrument of the
        track it is dropped on), its role and sub-role the folder's. Returns the files made;
        files that can't be read add to `errors`. */
    torq::Array<torq::File> importMidi (const torq::Array<torq::File>& files, const torq::StringArray& path,
                                        std::shared_ptr<const torq::XmlElement> voice, torq::StringArray& errors) const;

    /** Packs: a folder's sequences and kits (and those in the folders below it) zipped into one
        file to share, each under its path from the library ("Drums/Kick/Thump.tqseq").
        Returns an error, or empty; `count` is how many went in. */
    static constexpr const char* packExtension = ".tqpack";
    torq::String savePack (const torq::StringArray& path, const torq::File& pack, int& count) const;

    /** Opens a pack (or any zip of sequences) into the library: each sequence into the folder of
        its role and sub-role (the Inbox with none or one not known), each kit into Kits, under its
        own file name, numbered when one of that name is there ("Name 2"). Files in it that are
        neither are skipped. Returns the files made; what couldn't be read adds to `errors`. */
    torq::Array<torq::File> openPack (const torq::File& pack, torq::StringArray& errors) const;

private:
    torq::File folder;
};
