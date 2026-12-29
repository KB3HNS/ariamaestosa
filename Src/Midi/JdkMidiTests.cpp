/*
 This program is free software; you can redistribute it and/or modify
 it under the terms of the GNU General Public License as published by
 the Free Software Foundation; either version 2 of the License, or
 (at your option) any later version.

 This program is distributed in the hope that it will be useful,
 but WITHOUT ANY WARRANTY; without even the implied warranty of
 MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 GNU General Public License for more details.

 You should have received a copy of the GNU General Public License along
 with this program; if not, write to the Free Software Foundation, Inc.,
 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA.
 */


// Tests for the bundled libjdkmidi. They are kept here so that the library itself does not depend on Aria.

#ifdef _MORE_DEBUG_CHECKS

#include "UnitTest.h"

#include "jdksmidi/world.h"
#include "jdksmidi/file.h"
#include "jdksmidi/filewrite.h"

#include <vector>

namespace TestJdkMidi
{
    using namespace jdksmidi;

    struct VariableLengthSample
    {
        unsigned long value;
        std::vector<unsigned char> bytes;
    };

    /** Examples taken from the Standard MIDI File specification */
    static const std::vector<VariableLengthSample> SAMPLES =
    {
        { 0x00,      { 0x00 } },
        { 0x7F,      { 0x7F } },
        { 0x80,      { 0x81, 0x00 } },
        { 0x2000,    { 0xC0, 0x00 } },
        { 0x3FFF,    { 0xFF, 0x7F } },
        { 0x4000,    { 0x81, 0x80, 0x00 } },
        { 0xFFFFFFF, { 0xFF, 0xFF, 0xFF, 0x7F } }
    };

    class ByteStream : public MIDIFileWriteStream
    {
    public:
        std::vector<unsigned char> bytes;

        virtual long Seek(long, int) { return 0; }
        virtual int WriteChar(int c) { bytes.push_back((unsigned char)c); return 1; }
    };

    class Writer : public MIDIFileWrite
    {
    public:
        Writer(MIDIFileWriteStream* stream) : MIDIFileWrite(stream) {}
        using MIDIFileWrite::WriteVariableNum;
    };

    UNIT_TEST( TestFileWriteVariableNum )
    {
        for (const VariableLengthSample& sample : SAMPLES)
        {
            ByteStream stream;
            Writer writer(&stream);
            const int count = writer.WriteVariableNum(sample.value);
            require_e(count, ==, (int)sample.bytes.size(), "number of bytes reported");
            require(stream.bytes == sample.bytes, "bytes written to the stream");
        }
    }

    UNIT_TEST( TestWriteVariableLengthNumber )
    {
        for (const VariableLengthSample& sample : SAMPLES)
        {
            unsigned char buffer[8];
            unsigned char* end = MIDIFile::WriteVariableLengthNumber(sample.value, buffer);
            require(std::vector<unsigned char>(buffer, end) == sample.bytes, "bytes written to the buffer");
        }
    }
}

#endif
