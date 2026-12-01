#pragma once

#include <torq/TorqHeader.h>

/** The Universal Category System's categories (v8.2.1, universalcategorysystem.com, a public
    domain initiative), bundled with the app: 82 categories of 753 subcategories, each with its
    CatID (e.g. DOORWood for DOORS / WOOD), CatShort, explanation and synonyms.

    A sound's category comes from its name when that follows UCS (CatID_FXName_CreatorID_SourceID:
    the part before the first underscore is a CatID), or from its iXML metadata (USER CATID, the
    ASWG catId, or USER CATEGORY and SUBCATEGORY), or is set by hand. */
namespace Ucs
{
    struct Entry
    {
        torq::String category, subCategory, catId, catShort, explanation;
        torq::StringArray synonyms;

        torq::String describe() const      { return category + " / " + subCategory; }
    };

    /** Every subcategory, in the list's order (by category, then subcategory). */
    const std::vector<Entry>& list();

    /** The 82 categories, in order. */
    torq::StringArray categories();

    /** The subcategories of a category, in order. */
    std::vector<const Entry*> subCategoriesOf (const torq::String& category);

    /** The entry with this CatID, matched exactly or else ignoring case; null for none. */
    const Entry* byCatId (const torq::String&);

    /** The entry with this category and subcategory (ignoring case); null for none. */
    const Entry* byNames (const torq::String& category, const torq::String& subCategory);

    /** The CatID that starts a UCS file name (before its first underscore), in its own case
        ("Wind_Chimes" and "beep_glitch" are ordinary names, not WIND and BEEP); null for none. */
    const Entry* fromName (const torq::String& nameWithoutExtension);

    /** The category an iXML chunk gives: USER CATID, else the ASWG catId, else USER CATEGORY and
        SUBCATEGORY; null for none (or for XML that doesn't parse). */
    const Entry* fromIXml (const torq::String& xml);
}
