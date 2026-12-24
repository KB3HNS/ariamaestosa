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

#ifdef _ALSA

#include "Midi/Players/Alsa/FluidSynthLauncher.h"
#include "AriaCore.h"
#include "Dialogs/WaitWindow.h"
#include "PreferencesData.h"

#include <iostream>
#include <stdio.h>
#include <string.h>
#include <string>

#include <wx/wx.h>
#include <wx/filename.h>
#include <wx/utils.h>

static const wxString FLUIDSYNTH_COMMAND = wxT("fluidsynth");
static const wxString FLUIDSYNTH_NAME = wxT("FluidSynth");
static const int SOFT_SYNTH_BASIC_TIMER = 300;
static const int SOFT_SYNTH_TIMER = 1000; // 1s
static const int SOFT_SYNTH_SLICE = 50000000; // in bytes - 50 Mo

using namespace AriaMaestosa;

namespace
{

bool isExeRunning(const wxString& command)
{
     // start by checking if exe is already running
    FILE * commandOutput;
    char output[128];
    int amountRead = 1;
    std::string fullOutput;


    commandOutput = popen("ps -A", "r");
    if (commandOutput != NULL)
    {
        while (amountRead > 0)
        {
            amountRead = fread(output, 1, 127, commandOutput);
            if (amountRead <= 0)
            {
                break;
            }
            else
            {
                output[amountRead] = '\0';
                fullOutput += output;
                //std::cout << output << std::endl;
            }
        } // end while
        
        pclose(commandOutput);
    } // end if
    

    const bool isRunning = fullOutput.find(command.mb_str()) != std::string::npos;
    
    return isRunning;
}

// ----------------------------------------------------------------------------------------------------------

void runSoftSynth(const wxString& soundfontPath)
{
    wxString cmd(FLUIDSYNTH_COMMAND 
        + wxT(" -a pulseaudio -l --server -i '") + soundfontPath + wxT("'"));
    
    wxExecute(cmd, wxEXEC_ASYNC);
}

// ----------------------------------------------------------------------------------------------------------

void launchFluidSynth(const wxString& soundFontPath)
{
    wxULongLong fileSize = wxFileName::GetSize(soundFontPath);
    
    if (fileSize!=wxInvalidSize)
    {
        int filePartCount;

        WaitWindow::show((wxWindow*)getMainFrame(), _("Loading ") + FLUIDSYNTH_NAME, true);

        std::cout << "Launching " << FLUIDSYNTH_NAME.mb_str() << " ALSA deamon" << std::endl;
        runSoftSynth(soundFontPath);

        wxMilliSleep(SOFT_SYNTH_BASIC_TIMER);

        filePartCount = (int)fileSize.ToULong() / SOFT_SYNTH_SLICE + 1;

        for (int i=0 ; i<filePartCount ; i++)
        {
            WaitWindow::setProgress(i * 100 / filePartCount);
            wxMilliSleep(SOFT_SYNTH_TIMER);
        }

        WaitWindow::hide();
    }
    else
    {
        std::cout << "Soundfont could not be read" << std::endl;
    }
}

}

// ----------------------------------------------------------------------------------------------------------

void AriaMaestosa::launchFluidSynthIfNeeded()
{
    wxString soundBank;
    wxString settingsSoundFontPath;
    bool soundFontExists;
    
    soundBank = PreferencesData::getInstance()->getValue(SETTING_ID_SOUNDBANK);
    settingsSoundFontPath = (soundBank == SYSTEM_BANK ? DEFAULT_SOUNDFONT_PATH : soundBank);
    soundFontExists = wxFileExists(settingsSoundFontPath);
    if (isExeRunning(FLUIDSYNTH_COMMAND))
    {
        std::cout << FLUIDSYNTH_NAME.mb_str() << " appears to be already running. " << std::endl;
        
        if (soundFontExists)
        {
            char output[256];
            FILE* commandOutput;
            wxString outputString;
            wxString psCommand;

            psCommand = wxT("ps x --cols 255 | grep ") + FLUIDSYNTH_COMMAND;
            commandOutput = popen(psCommand.mb_str(), "r");
            memset(output,0,256);
            if (commandOutput != NULL)
            {
                if (fread(output, 1, 255, commandOutput) == 0) output[0] = 0;
                outputString = wxString::FromUTF8(output);
                pclose(commandOutput);
                
                if (psCommand.Find(FLUIDSYNTH_COMMAND)!=wxNOT_FOUND)
                {
                    wxString currentsoundFontPath;
                    int firstTokenPos;
                    int secondTokenPos;
                    
                    firstTokenPos = outputString.Find(wxT("-i "));
                    
                    if (firstTokenPos!=wxNOT_FOUND)
                    {
                        currentsoundFontPath = outputString.Mid(firstTokenPos+3);
                        secondTokenPos = currentsoundFontPath.Find(wxT("\n"));
                        if (secondTokenPos!=wxNOT_FOUND)
                        {
                            currentsoundFontPath = currentsoundFontPath.Mid(0, secondTokenPos);
                            
                            // relaunches if soundfont has changed
                            if (!currentsoundFontPath.IsEmpty() && currentsoundFontPath!=settingsSoundFontPath)
                            {
                                wxString killCommand = wxT("killall ") + FLUIDSYNTH_COMMAND;
                                wxExecute(killCommand, wxEXEC_SYNC);
                                
                                launchFluidSynth(settingsSoundFontPath);
                            }
                        }
                    }
                }
            }
        }
    }
    else
    {
        if (soundFontExists)
        {
            launchFluidSynth(settingsSoundFontPath);
        }
    }
}

#endif
