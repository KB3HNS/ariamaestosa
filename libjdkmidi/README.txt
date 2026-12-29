*** MODIFIED VERSION ***

This is not the original libjdkmidi (also called jdksmidi). It is a copy that is
maintained as part of Aria Maestosa, and it differs from the original: unused
classes were removed, and bugs and compiler warnings were fixed.

  * The changes are listed at the end of CHANGELOG.txt.
  * Do not replace this directory with an upstream release, the changes would be lost.
  * Please do not report problems with this copy to the original authors.
  * MIDI Show Control and the AdvancedSequencer class, which the original
    documentation mentions or includes, are no longer available here.
  * The project files in the "build" directory are not maintained. Aria compiles
    the library directly, see the SConstruct file of Aria.

The original README follows.

------------------------------------------------------------------------------

J.D. Koftinoff Software, Ltd's C++ MIDI Library Source Code
web: www.jdkoftinoff.com
email: jeffk@jdkoftinoff.com

Released under the GPL (GNU PUBLIC LICENSE): Apr 27, 2004

For details of the GPL please see the file:
       COPYING


Please see the documentation in the subdirectory: 
       docs


This library was originally a collection of utility functions for MIDI written in C back in 1986 for the Atari ST computer. Since then it has evolved into a fairly powerful C++ MIDI Library including:

    * MIDI parsing
    * MIDI Show Control message creation and handling
    * Standard MIDI File type 0 and type 1 reading and writing
    * Timestamped MIDI message and System Exclusive encapsulation
    * Efficient MIDI Track objects for sequencing
    * MIDI Track objects for editing MIDI events
    * MIDI message process chains
    * Containers for multiple MIDI Tracks with iterators
    * MIDI Sequencer core for sequencing and triggering GUI events
    * MIDI Driver abstractions for I/O and sequencing
    * MIDI Driver implementation for Win32 for I/O and sequencing
    * Tempo calculations
    * MIDI Matrix to count note on's and off's and hold pedals to avoid stuck notes and all-notes-off problems when merging midi streams
    * SMPTE management and calculations 

