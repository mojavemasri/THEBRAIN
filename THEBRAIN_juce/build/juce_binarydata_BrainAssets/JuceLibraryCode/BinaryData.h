/* =========================================================================================

   This is an auto-generated file: Any edits you make may be overwritten!

*/

#pragma once

namespace BinaryData
{
    extern const char*   centre_jpg;
    const int            centre_jpgSize = 134544;

    extern const char*   left_jpg;
    const int            left_jpgSize = 87038;

    extern const char*   live_jpg;
    const int            live_jpgSize = 81626;

    extern const char*   right_jpg;
    const int            right_jpgSize = 57437;

    extern const char*   choir_preset_yaml;
    const int            choir_preset_yamlSize = 89;

    extern const char*   default_theme_yaml;
    const int            default_theme_yamlSize = 149;

    extern const char*   glitch_preset_yaml;
    const int            glitch_preset_yamlSize = 98;

    extern const char*   init_preset_yaml;
    const int            init_preset_yamlSize = 11;

    extern const char*   sonics_theme_yaml;
    const int            sonics_theme_yamlSize = 140;

    extern const char*   underwater_preset_yaml;
    const int            underwater_preset_yamlSize = 94;

    // Number of elements in the namedResourceList and originalFileNames arrays.
    const int namedResourceListSize = 10;

    // Points to the start of a list of resource names.
    extern const char* namedResourceList[];

    // Points to the start of a list of resource filenames.
    extern const char* originalFilenames[];

    // If you provide the name of one of the binary resource variables above, this function will
    // return the corresponding data and its size (or a null pointer if the name isn't found).
    const char* getNamedResource (const char* resourceNameUTF8, int& dataSizeInBytes);

    // If you provide the name of one of the binary resource variables above, this function will
    // return the corresponding original, non-mangled filename (or a null pointer if the name isn't found).
    const char* getNamedResourceOriginalFilename (const char* resourceNameUTF8);
}
