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

#include "Actions/Paste.h"
#include "Editors/ControllerEditor.h"
#include "GUI/GraphicalSequence.h"
#include "GUI/MainFrame.h"
#include "GUI/MainPane.h"
#include "Midi/MeasureData.h"
#include "Midi/Sequence.h"
#include "PreferencesData.h"

#include "irrXML/irrXML.h"

using namespace AriaMaestosa;

// ----------------------------------------------------------------------------------------------------------

GraphicalSequence::GraphicalSequence(Sequence* s) : m_name_renderer(s->getNameModel(), false)
{
    m_sequence              = s;
    reordering_newPosition  = -1;
    x_scroll_upon_copying   = -1;
    m_measure_bar           = new MeasureBar(s->getMeasureData(), this);
    m_zoom                  = (128.0/(s->ticksPerQuarterNote()*4));
    m_zoom_percent          = 100;
    m_vertical_zoom_percent = 100;
    m_dock_height           = 0;
    m_maximize_track_mode   = false;
    m_x_scroll_in_pixels    = 0;
    y_scroll                = 0;
    reorderYScroll          = 0;
    
    m_name_renderer.setMaxWidth(155); // FIXME - won't work if lots of sequences are open (tabs will begin to get smaller)
    m_name_renderer.setFont( getSequenceFilenameFont() );
    
    s->addTrackSetListener(this);
}

void GraphicalSequence::createViewForTrack(Track* t)
{
    ASSERT(t->getSequence() == m_sequence);
    
    ASSERT( getGraphicsFor(t) == NULL );
    GraphicalTrack* gt = new GraphicalTrack(t, this, t->getMagneticGrid());
    m_gtracks.push_back(gt);
    gt->createEditors();
}

void GraphicalSequence::createViewForTracks(int id)
{    
    if (id == -1)
    {
        const int count = m_sequence->getTrackAmount();
        for (int n=0; n<count; n++)
        {
            Track* t = m_sequence->getTrack(n);
            createViewForTrack(t);
        }
    }
    else
    {
        Track* t = m_sequence->getTrack(id);
        ASSERT( getGraphicsFor(t) == NULL );
        createViewForTrack(t);
    }
}

// ----------------------------------------------------------------------------------------------------------

void GraphicalSequence::onTrackAdded(Track* t)
{
    createViewForTrack(t);
}

// ----------------------------------------------------------------------------------------------------------

void GraphicalSequence::onTrackRemoved(Track* t)
{    
    GraphicalTrack* gt = getGraphicsFor(t);
    
    const int count = m_gtracks.size();
    for (int n=0; n<count; n++)
    {
        m_gtracks[n].onTrackRemoved(t);
    }
    
    gt->onTrackRemoved(t);
    
    ASSERT(gt != NULL);
    
    const bool success = m_gtracks.erase(gt);
    ASSERT(success);
}

// ----------------------------------------------------------------------------------------------------------

GraphicalTrack* GraphicalSequence::getGraphicsFor(const Track* t)
{
    const int count = m_gtracks.size();
    for (int n=0; n<count; n++)
    {
        if (m_gtracks[n].getTrack() == t) return m_gtracks.get(n);
    }
    
    return NULL;
}

// ----------------------------------------------------------------------------------------------------------

const GraphicalTrack* GraphicalSequence::getGraphicsFor(const Track* t) const
{
    const int count = m_gtracks.size();
    for (int n=0; n<count; n++)
    {
        if (m_gtracks[n].getTrack() == t) return m_gtracks.getConst(n);
    }
    
    return NULL;
}

// ----------------------------------------------------------------------------------------------------------

/**
  * @return the editor of the track that note commands should use: the focused one, unless that is the
  *         controller editor (which can't handle notes), in which case any note editor shown for the
  *         track. NULL if the track shows no note editor.
  */
static Editor* getNoteEditor(GraphicalTrack* gtrack)
{
    if (gtrack == NULL) return NULL;
    
    Editor* focused = gtrack->getFocusedEditor();
    if (focused != NULL and focused->getNotationType() != CONTROLLER) return focused;
    
    const NotationType note_editors[] = { KEYBOARD, SCORE, GUITAR, DRUM };
    for (int n=0; n<4; n++)
    {
        if (gtrack->getTrack()->isNotationTypeEnabled(note_editors[n])) return gtrack->getEditorFor(note_editors[n]);
    }
    return NULL;
}

// ----------------------------------------------------------------------------------------------------------

/** @return the controller editor of the track if it is shown, otherwise NULL */
static ControllerEditor* getShownControllerEditor(GraphicalTrack* gtrack)
{
    if (gtrack == NULL or not gtrack->getTrack()->isNotationTypeEnabled(CONTROLLER)) return NULL;
    return gtrack->getControllerEditor();
}

// ----------------------------------------------------------------------------------------------------------

void GraphicalSequence::copy()
{
    // notes only; control events have their own command (see copyControlEvents)
    m_sequence->copy();
    x_scroll_upon_copying = m_x_scroll_in_pixels;
}

// ----------------------------------------------------------------------------------------------------------

void GraphicalSequence::paste()
{
    GraphicalTrack* gtrack = getCurrentTrack();
    Editor* editor = getNoteEditor(gtrack);
    if (editor == NULL)
    {
        wxBell();
        return;
    }
    
    gtrack->getTrack()->action( new Action::Paste(editor, false) );
    if (m_sequence->m_seq_data_listener != NULL) m_sequence->m_seq_data_listener->onSequenceDataChanged();
}

// ----------------------------------------------------------------------------------------------------------

void GraphicalSequence::pasteAtMouse()
{
    GraphicalTrack* gtrack = getCurrentTrack();
    Editor* editor = getNoteEditor(gtrack);
    if (editor == NULL)
    {
        wxBell();
        return;
    }
    
    gtrack->getTrack()->action( new Action::Paste(editor, true) );
    if (m_sequence->m_seq_data_listener != NULL) m_sequence->m_seq_data_listener->onSequenceDataChanged();
}

// ----------------------------------------------------------------------------------------------------------

void GraphicalSequence::copyControlEvents()
{
    ControllerEditor* editor = getShownControllerEditor(getCurrentTrack());
    if (editor == NULL)
    {
        wxBell();
        return;
    }
    editor->copySelection();
}

// ----------------------------------------------------------------------------------------------------------

void GraphicalSequence::pasteControlEventsAtMouse()
{
    ControllerEditor* editor = getShownControllerEditor(getCurrentTrack());
    if (editor == NULL)
    {
        wxBell();
        return;
    }
    
    if (editor->pasteAtMouse())
    {
        if (m_sequence->m_seq_data_listener != NULL) m_sequence->m_seq_data_listener->onSequenceDataChanged();
    }
}

// ----------------------------------------------------------------------------------------------------------

void GraphicalSequence::selectAllControlEvents()
{
    ControllerEditor* editor = getShownControllerEditor(getCurrentTrack());
    if (editor == NULL)
    {
        wxBell();
        return;
    }
    editor->selectAll(true);
    Display::render();
}

// ----------------------------------------------------------------------------------------------------------
// ------------------------------------------------ Scrolling -----------------------------------------------
// ----------------------------------------------------------------------------------------------------------

#if 0
#pragma mark -
#pragma mark Scrolling
#endif


int GraphicalSequence::getXScrollInMidiTicks() const
{
    return (int)round(m_x_scroll_in_pixels / m_zoom);
}


// ----------------------------------------------------------------------------------------------------------

void GraphicalSequence::setXScrollInMidiTicks(int value)
{
    ASSERT_E(value, >=, 0);
    
    m_x_scroll_in_pixels = value * m_zoom;
    
    ASSERT_E(m_x_scroll_in_pixels, >=, 0);
    
    if (m_x_scroll_in_pixels < 0.0f) m_x_scroll_in_pixels = 0.0f;
}

// ----------------------------------------------------------------------------------------------------------

void GraphicalSequence::setXScrollInPixels(int value)
{
    m_x_scroll_in_pixels = value;
    ASSERT_E(m_x_scroll_in_pixels, >=, 0);

    const int editor_size = Display::getWidth() - 100;
    const int total_size  = m_measure_bar->getTotalPixelAmount();
        
    if (m_x_scroll_in_pixels < 0) m_x_scroll_in_pixels = 0;
    if (m_x_scroll_in_pixels >= total_size - editor_size)
    {
        if (total_size > editor_size)
        {
            m_x_scroll_in_pixels = total_size - editor_size - 1;
        }
        else
        {
            // special case where song is short enough to be fully visible
            m_x_scroll_in_pixels = 0;
        }
    }
    ASSERT_E(m_x_scroll_in_pixels, >=, 0);

    Display::render();
}

// ----------------------------------------------------------------------------------------------------------

void GraphicalSequence::setYScroll(int value)
{
    y_scroll = value;
}

// ----------------------------------------------------------------------------------------------------------
// ----------------------------------------------------------------------------------------------------------

#if 0
#pragma mark -
#endif

void GraphicalSequence::setZoom(int zoom)
{
    m_zoom = (float)zoom * 1.28 / ((float)m_sequence->ticksPerQuarterNote() * 4.0);
    m_zoom_percent = zoom;
}

// ----------------------------------------------------------------------------------------------------------

void GraphicalSequence::setVerticalZoom(int percent)
{
    if (percent < MIN_VERTICAL_ZOOM) percent = MIN_VERTICAL_ZOOM;
    if (percent > MAX_VERTICAL_ZOOM) percent = MAX_VERTICAL_ZOOM;
    
    m_vertical_zoom_percent = percent;
    
    const int count = m_gtracks.size();
    for (int n=0; n<count; n++)
    {
        m_gtracks[n].onVerticalZoomChanged();
    }
}

// ----------------------------------------------------------------------------------------------------------

int GraphicalSequence::getTotalHeight() const
{
    
    int totalHeight=0;
    
    const int count = m_gtracks.size();
    for (int n=0; n<count; n++)
    {
        totalHeight += m_gtracks[n].getTotalHeight() + 10;
    }
    
    if (m_sequence->getMeasureData()->isExpandedMode()) totalHeight += 20;
    
    return totalHeight;
}

// ----------------------------------------------------------------------------------------------------------
// ------------------------------------------------ Render --------------------------------------------------
// ----------------------------------------------------------------------------------------------------------

#if 0
#pragma mark -
#pragma mark Render
#endif

void GraphicalSequence::renderTracks(int currentTick, RelativeXCoord mousex, int mousey, int mousey_initial, int from_y)
{
    const int draggedTrack = getMainFrame()->getMainPane()->getDraggedTrackID();
    
    // draw tracks normally
    if (draggedTrack == -1)
    {
        reorderYScroll=0;
        
        int y = from_y - y_scroll;
        const int trackAmount  = m_sequence->getTrackAmount();
        const int currentTrack = m_sequence->getCurrentTrackID();
        
        ASSERT(m_gtracks.size() == trackAmount);
        
        for (int n=0; n<trackAmount; n++)
        {
            Track* track = m_sequence->getTrack(n);
            track->setId(n);
            y = getGraphicsFor(track)->render(y, currentTick, (n == currentTrack));
        }
        
    }
    // reordering
    else
    {
        reordering_newPosition = draggedTrack;
        
        // draw tracks before current
        int first_y = mousey_initial - reorderYScroll;
        
        for (int trackid=draggedTrack-1; trackid>=0; trackid--)
        {
            Track* track = m_sequence->getTrack(trackid);
            if (getGraphicsFor(track)->isDocked()) continue;
            
            first_y =  mousey_initial - (draggedTrack - trackid)*50 - reorderYScroll;
            getGraphicsFor(track)->renderHeader(0, first_y, true);
            if (mousey < mousey_initial - (draggedTrack-trackid)*50+25 - reorderYScroll) reordering_newPosition=trackid;
        }
        
        // draw tracks after current
        int last_y = mousey_initial - reorderYScroll;
        
        const int trackCount = m_sequence->getTrackAmount();
        for (int trackid=draggedTrack+1; trackid<trackCount; trackid++)
        {
            Track* track = m_sequence->getTrack(trackid);
            GraphicalTrack* gtrack = getGraphicsFor(track);
            
            if (gtrack->isDocked()) continue;
            
            last_y = mousey_initial + (trackid - draggedTrack)*50 - reorderYScroll;
            gtrack->renderHeader(0, last_y, true);
            if (mousey > mousey_initial + (trackid - draggedTrack)*50 + 25 - reorderYScroll)
            {
                reordering_newPosition = trackid + 1;
            }
        }
        
        // scroll up or down if mouse goes to the edges
        if (mousey < 100)
        {
            if (mousey > first_y)
                reorderYScroll -= (100-mousey)*4/100;
        }
        
        if (mousey > Display::getHeight()-100)
        {
            if (mousey < last_y+50)
                reorderYScroll += (mousey - Display::getHeight()+100)*4/100;
        }
        
        // draw track the user is dragging
        getGraphicsFor(m_sequence->getTrack(draggedTrack))->renderHeader(0, mousey, true, true);
        
        const int arrow_y = (reordering_newPosition > draggedTrack) ?
        mousey_initial + (reordering_newPosition - draggedTrack)*50 - 5 - reorderYScroll :
        mousey_initial - (draggedTrack - reordering_newPosition)*50 - 5 - reorderYScroll;
        
        AriaRender::primitives();
        AriaRender::color(1,0,0);
        AriaRender::line(26, arrow_y, 10, arrow_y);
        AriaRender::triangle( 35, arrow_y,
                             25, arrow_y - 5,
                             25, arrow_y + 5);
    }//end if
    
}


// ----------------------------------------------------------------------------------------------------------
// ------------------------------------------------ Mouse Rvents --------------------------------------------
// ----------------------------------------------------------------------------------------------------------

#if 0
#pragma mark -
#pragma mark Mouse Events
#endif

void GraphicalSequence::mouseHeldDown(RelativeXCoord mousex_current, int mousey_current,
                                      RelativeXCoord mousex_initial, int mousey_initial)
{
    const int draggedTrack = getMainFrame()->getMainPane()->getDraggedTrackID();
    
    // if reordering tracks
    if (draggedTrack != -1)
    {
        Display::render();
        return;
    }
    
    // dispatch event to all tracks
    const int trackAmount = m_gtracks.size();
    for (int n=0; n<trackAmount; n++)
    {
        m_gtracks[n].getFocusedEditor()->mouseHeldDown(mousex_current, mousey_current,
                                                       mousex_initial, mousey_initial);
    }//next
    
}

// ----------------------------------------------------------------------------------------------------------

void GraphicalSequence::reorderTracks()
{
    const int draggedTrack = getMainFrame()->getMainPane()->getDraggedTrackID();
    
    if (reordering_newPosition == draggedTrack) return;
    if (reordering_newPosition == -1)           return;
    
    Track* dragged_track = m_sequence->getTrack(draggedTrack);
    
    // if we remove an element now, the IDs in the vector will be modified and reordering_newPosition may not be valid anymore.
    // so we just 'mark' the element we don't want anymore, and it will be removed just after adding the new item.
    m_sequence->tracks.markToBeRemoved(draggedTrack);
    m_sequence->tracks.add(dragged_track, reordering_newPosition);
    m_sequence->tracks.removeMarked();
    
    m_sequence->setCurrentTrackID(reordering_newPosition - 1);
    
    const int currentTrack = m_sequence->getCurrentTrackID();
    if (not (currentTrack >= 0))                                m_sequence->setCurrentTrackID(0);
    else if (not (currentTrack < m_sequence->getTrackAmount())) m_sequence->setCurrentTrackID(0);
}

// ----------------------------------------------------------------------------------------------------------

void GraphicalSequence::addToDock(GraphicalTrack* track)
{
    if (not m_dock.contains(track))
        m_dock.push_back(track);
    
    m_sequence->setCurrentTrackID(0);
    
    DisplayFrame::updateVerticalScrollbar();
}

// ----------------------------------------------------------------------------------------------------------

void GraphicalSequence::removeFromDock(GraphicalTrack* track)
{
    
    for (int n=0; n<m_dock.size(); n++)
    {
        if (&m_dock[n] == track)
        {
            m_dock.remove( n );
            return;
        }
    }
    DisplayFrame::updateVerticalScrollbar();
    
}

// ----------------------------------------------------------------------------------------------------------
// --------------------------------------------- Selection --------------------------------------------------
// ----------------------------------------------------------------------------------------------------------

#if 0
#pragma mark -
#pragma mark Selection
#endif

void GraphicalSequence::selectAll()
{
    // notes only; control events have their own command (see selectAllControlEvents)
    m_sequence->getCurrentTrack()->selectNote(ALL_NOTES, true, true);
    if (m_sequence->m_seq_data_listener != NULL) m_sequence->m_seq_data_listener->onSequenceDataChanged();
}

// ----------------------------------------------------------------------------------------------------------

void GraphicalSequence::selectNone()
{
    // clears every kind of selection: notes, control events and measures
    GraphicalTrack* gtrack = getGraphicsFor(m_sequence->getCurrentTrack());
    getMeasureBar()->unselect();
    gtrack->getTrack()->selectNote(ALL_NOTES, false, true);
    gtrack->getControllerEditor()->selectAll(false);
    Display::render();
    if (m_sequence->m_seq_data_listener != NULL) m_sequence->m_seq_data_listener->onSequenceDataChanged();
}

// ----------------------------------------------------------------------------------------------------------
// ------------------------------------------------ I/O -----------------------------------------------------
// ----------------------------------------------------------------------------------------------------------

#if 0
#pragma mark -
#pragma mark I/O
#endif

void GraphicalSequence::saveToFile(wxFileOutputStream& fileout)
{
    writeData("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n", fileout);
    writeData(wxT("<seqview xscroll=\"") + to_wxString(m_x_scroll_in_pixels) +
              wxT("\" yscroll=\"")       + to_wxString(y_scroll) +
              wxT("\" zoom=\"")          + to_wxString(m_zoom_percent) +
              wxT("\" vzoom=\"")         + to_wxString(m_vertical_zoom_percent) +
              wxT("\">\n"), fileout);
    
    m_sequence->saveToFile(fileout);
    
    writeData(wxT("</seqview>\n"), fileout);
}

// ----------------------------------------------------------------------------------------------------------

bool GraphicalSequence::readFromFile(irr::io::IrrXMLReader* xml)
{
    bool inSeqView = false;
	
	bool foundSequenceNode = false;
    
    if (xml == NULL)
    {
        std::cerr << "XML reader is NULL\n";
        return false;
    }
    
    int zoom = -1;
    
    // parse the file until end reached
    while (xml != NULL and xml->read())
    {
        
        switch (xml->getNodeType())
        {
            case irr::io::EXN_TEXT:
            {
                break;
            }
            case irr::io::EXN_ELEMENT:
            {
                if (strcmp("sequence", xml->getNodeName()) == 0)
                {
					foundSequenceNode = true;
                    if (inSeqView)
                    {
                        m_sequence->readFromFile(xml, this);
                    }
                    else
                    {
                        std::cerr << "WARNING: Found a misplaced <sequence> tag\n";
                        m_sequence->readFromFile(xml, this); // for backwards compatibility, try to continue anyway
                    }
                }
                // ---------- view ------
                else if (strcmp("seqview", xml->getNodeName()) == 0)
                {
                    inSeqView = true;
                    
                    const char* xscroll_c = xml->getAttributeValue("xscroll");
                    if (xscroll_c != NULL)
                    {
                        m_x_scroll_in_pixels = atoi( xscroll_c );
                        ASSERT_E(m_x_scroll_in_pixels, >=, 0);
                    }
                    else
                    {
                        m_x_scroll_in_pixels = 0;
                        std::cerr << "Missing info from file: x scroll" << std::endl;
                    }
                    
                    if (m_x_scroll_in_pixels < 0)
                    {
                        std::cerr << "Wrong x_scroll_in_pixels: " << m_x_scroll_in_pixels << std::endl;
                        m_x_scroll_in_pixels = 0;
                    }
                    
                    const char* yscroll_c = xml->getAttributeValue("yscroll");
                    if ( yscroll_c != NULL )
                    {
                        y_scroll = atoi( yscroll_c );
                    }
                    else
                    {
                        y_scroll = 0;
                        std::cerr << "Missing info from file: y scroll" << std::endl;
                    }
                    
                    if (y_scroll < 0)
                    {
                        std::cerr << "Wrong y_scroll: " << y_scroll << std::endl;
                        y_scroll = 0;
                    }
                    
                    // Set now, before the tracks are read, because the scrolling saved for each editor is
                    // relative to the zoomed height. Files made by older versions don't have this attribute.
                    const char* vzoom_c = xml->getAttributeValue("vzoom");
                    setVerticalZoom( vzoom_c != NULL ? atoi(vzoom_c) : 100 );
                    
                    const char* zoom_c = xml->getAttributeValue("zoom");
                    if (zoom_c != NULL)
                    {
                        int zoom_i = atoi(zoom_c);
                        if (zoom_i > 0 and zoom_i < 501) zoom = zoom_i;
                        else return false;
                    }
                    else
                    {
                        setZoom( 100 );
                        std::cerr << "Missing info from file: zoom" << std::endl;
                    }
                    
                    if (m_zoom <= 0)
                    {
                        std::cerr << "Fatal Error: Wrong Zoom: " << m_zoom 
                        << "(char* = " << zoom_c << ") " << std::endl;
                        setZoom( 100 );
                    }
                    
                }
                break;
            }
                
            case irr::io::EXN_ELEMENT_END:
            {
                if (strcmp("seqview", xml->getNodeName()) == 0)
                {
                    inSeqView = false;
                }
                break;
            }
                
            default:
            {
                break;
            }
        } // end switch
    } // end while
    
    // It's important to set zoom last because beat resolution has not yet been set at the time we read the zoom value
    if (zoom != -1)
    {
        setZoom( zoom );
    }
    else
    {
        setZoom(100);
    }

    DisplayFrame::updateHorizontalScrollbar( m_x_scroll_in_pixels );
    
    if (not foundSequenceNode)
    {
        std::cerr << "ERROR: File contains no sequence node\n";
        return false;
    }
	
    return true;
}

// ----------------------------------------------------------------------------------------------------------

// ------------------------------------------------ UNIT TESTS ----------------------------------------------
// ----------------------------------------------------------------------------------------------------------

#include "Editors/DrumEditor.h"
#include "Editors/GuitarEditor.h"
#include "Editors/KeyboardEditor.h"
#include "Editors/ScoreEditor.h"
#include "GUI/ImageProvider.h"
#include "UnitTest.h"
#include "UnitTestUtils.h"

#include <wx/filename.h>
#include <wx/image.h>
#include <wx/wfstream.h>

namespace TestVerticalZoom
{
    using namespace AriaMaestosa;
    
    UNIT_TEST( TestScoreNoteHitArea )
    {
        // not zoomed: note heads are higher than levels
        require(    ScoreEditor::isOnNote( 98, 100, 105, 102, 4, 5), "top of the note head");
        require(not ScoreEditor::isOnNote( 97, 100, 105, 102, 4, 5), "above the note head");
        require(    ScoreEditor::isOnNote(107, 100, 105, 102, 4, 5), "bottom of the note head");
        require(not ScoreEditor::isOnNote(108, 100, 105, 102, 4, 5), "below the note head");
        
        // zoomed: the whole level, and nothing of the next ones
        require(    ScoreEditor::isOnNote(100, 100, 120, 110, 4, 5), "top of the level");
        require(not ScoreEditor::isOnNote( 99, 100, 120, 110, 4, 5), "previous level");
        require(    ScoreEditor::isOnNote(119, 100, 120, 110, 4, 5), "bottom of the level");
        require(not ScoreEditor::isOnNote(120, 100, 120, 110, 4, 5), "next level");
    }
    
    /** Rows are drawn with rowToPixels and clicked with pixelsToRow, they must agree at every possible zoom */
    UNIT_TEST( TestRowsAreSnappedToPixels )
    {
        const int base_steps[] = { 5, 10 };
        for (int b=0; b<2; b++)
        {
            const int base = base_steps[b];
            for (int zoom=GraphicalSequence::MIN_VERTICAL_ZOOM; zoom<=GraphicalSequence::MAX_VERTICAL_ZOOM; zoom++)
            {
                const float step = Editor::zoomYStep(base, zoom);
                for (int row=0; row<132; row++)
                {
                    const int from = Editor::rowToPixels(row, step);
                    const int to   = Editor::rowToPixels(row + 1, step);
                    require(fabsf(from - row*step) <= 0.51f, "rounding errors don't add up");
                    require(to - from >= floorf(step) and to - from <= ceilf(step), "heights differ by at most 1");
                    require_e(Editor::pixelsToRow(from, step),   ==, row, "first pixel of the row");
                    require_e(Editor::pixelsToRow(to - 1, step), ==, row, "last pixel of the row");
                }
            }
        }
        
        // unlike with whole steps, 1% makes a difference
        require_e(Editor::rowToPixels(73, Editor::zoomYStep(5, 100)), ==, 365, "score height at 100%");
        require_e(Editor::rowToPixels(73, Editor::zoomYStep(5, 101)), ==, 369, "score height at 101%");
        require_e(Editor::pixelsToRow(-1, 5.0f), ==, -1, "above the first row");
    }
    
#ifdef RENDERER_WXWIDGETS
    // creating tracks needs images, and with the OpenGL renderer they can't be loaded without a window
    
    const int EDITOR_Y = 50;
    const int EDITOR_H = 200;
    
    /** A sequence with one track, and the editors of that track */
    struct Fixture
    {
        OwnerPtr<GraphicalSequence> m_gseq;
        TestSequenceProvider m_provider;
        Track* m_track;
        GraphicalTrack* m_gtrack;
        
        Fixture() : m_gseq( new GraphicalSequence(new Sequence(NULL, NULL, NULL, NULL, false)) ),
                    m_provider( m_gseq->getModel() )
        {
            if (not ImageProvider::imagesLoaded())
            {
                // unit tests run before the application sets this up
                if (wxImage::FindHandler(wxBITMAP_TYPE_PNG) == NULL) wxInitAllImageHandlers();
                ImageProvider::loadImages();
            }
            
            AriaMaestosa::setCurrentSequenceProvider(&m_provider);
            m_track = m_gseq->getModel()->addTrack();
            m_gtrack = m_gseq->getGraphicsFor(m_track);
            
            const NotationType types[] = { KEYBOARD, SCORE, GUITAR, DRUM, CONTROLLER };
            for (int n=0; n<5; n++)
            {
                m_gtrack->getEditorFor(types[n])->updatePosition(EDITOR_Y, EDITOR_Y + EDITOR_H, 800, EDITOR_H);
            }
        }
        
        KeyboardEditor* keyboard() { return m_gtrack->getKeyboardEditor(); }
        ScoreEditor*    score()    { return m_gtrack->getScoreEditor();    }
        GuitarEditor*   guitar()   { return m_gtrack->getGuitarEditor();   }
    };
    
    UNIT_TEST( TestOnlyNoteEditorsZoom )
    {
        Fixture f;
        require_e(f.keyboard()->getYStep(), ==, 10, "default keyboard step");
        require_e(f.score()->getYStep(),    ==, 5,  "default score step");
        require_e(f.guitar()->getYStep(),   ==, 10, "default tablature step");
        
        const float horizontal = f.m_gseq->getZoom();
        f.m_gseq->setVerticalZoom(300);
        require_e(f.keyboard()->getYStep(), ==, 30, "zoomed keyboard step");
        require_e(f.score()->getYStep(),    ==, 15, "zoomed score step");
        require_e(f.guitar()->getYStep(),   ==, 30, "zoomed tablature step");
        require_e(f.m_gtrack->getEditorFor(DRUM)->getYStep(),       ==, 10, "drums don't zoom");
        require_e(f.m_gtrack->getEditorFor(CONTROLLER)->getYStep(), ==, 10, "controllers don't zoom");
        require_e(f.m_gseq->getZoom(), ==, horizontal, "horizontal zoom is independent");
        
        // tracks added later must be like the others
        Track* added = f.m_gseq->getModel()->addTrack();
        require_e(f.m_gseq->getGraphicsFor(added)->getScoreEditor()->getYStep(), ==, 15, "step in a new track");
        
        f.m_gseq->setVerticalZoom(100);
        require_e(f.score()->getYStep(), ==, 5, "back to the default step");
    }
    
    UNIT_TEST( TestZoomIsKeptInRange )
    {
        Fixture f;
        f.m_gseq->setVerticalZoom(0);
        require_e(f.m_gseq->getVerticalZoomInPercent(), ==, 100, "too small");
        f.m_gseq->setVerticalZoom(10000);
        require_e(f.m_gseq->getVerticalZoomInPercent(), ==, 500, "too large");
    }
    
    UNIT_TEST( TestZoomKeepsCenter )
    {
        Fixture f;
        Editor* editors[] = { f.keyboard(), f.score() };
        for (int e=0; e<2; e++)
        {
            Editor* editor = editors[e];
            f.m_gseq->setVerticalZoom(100);
            editor->setScrollbarPosition(0.4f);
            const float before = (editor->getYScrollInPixels() + EDITOR_H/2.0f) / editor->getYStep();
            
            for (int zoom=101; zoom<=500; zoom++)
            {
                f.m_gseq->setVerticalZoom(zoom);
                const float after = (editor->getYScrollInPixels() + EDITOR_H/2.0f) / editor->getYStep();
                require(fabsf(after - before) < 1.0f, "the same row stays at the center");
            }
        }
    }
    
    /** The point of zooming: the whole height of a zoomed row gives the same note */
    UNIT_TEST( TestAddNoteWhenZoomed )
    {
        Fixture f;
        f.m_gseq->setVerticalZoom(400);
        
        // keyboard
        KeyboardEditor* keyboard = f.keyboard();
        const int row = keyboard->getYScrollInPixels()/40 + 2;
        const int row_y = EDITOR_Y + row*40 - keyboard->getYScrollInPixels();
        keyboard->addNote(0,   100, row_y);
        keyboard->addNote(200, 300, row_y + 39);
        keyboard->addNote(400, 500, row_y + 40);
        require_e(f.m_track->getNoteAmount(), ==, 3, "notes added in the keyboard editor");
        require_e(f.m_track->getNotePitchID(0), ==, row,     "top of the row");
        require_e(f.m_track->getNotePitchID(1), ==, row,     "bottom of the row");
        require_e(f.m_track->getNotePitchID(2), ==, row + 1, "next row");
        
        // score
        ScoreEditor* score = f.score();
        const int level = score->getScoreMidiConverter()->getScoreCenterCLevel();
        const int center = score->levelToCenterY(level);
        const int pitch = score->getScoreMidiConverter()->levelToNote(level);
        score->addNote(600,  700,  center - 10);
        score->addNote(800,  900,  center + 9);
        score->addNote(1000, 1100, center + 10);
        require_e(f.m_track->getNoteAmount(), ==, 6, "notes added in the score editor");
        require_e(f.m_track->getNotePitchID(3), ==, pitch, "top of the level");
        require_e(f.m_track->getNotePitchID(4), ==, pitch, "bottom of the level");
        require_e(f.m_track->getNotePitchID(5), !=, pitch, "next level");
    }
    
    /** Same, when rows are not a whole number of pixels high: what is clicked is what is drawn */
    UNIT_TEST( TestAddNoteAtFractionalZoom )
    {
        Fixture f;
        f.m_gseq->setVerticalZoom(137);
        KeyboardEditor* keyboard = f.keyboard();
        ScoreEditor* score = f.score();
        
        int count = 0;
        const int first = keyboard->getYScrollInPixels()/keyboard->getYStep() + 1;
        for (int row=first; row<first+10; row++)
        {
            // levelToY is one pixel below the edge of the row
            keyboard->addNote(count*100, count*100 + 50, keyboard->levelToY(row) - 1);
            require_e(f.m_track->getNotePitchID(count++), ==, row, "top of keyboard row");
            keyboard->addNote(count*100, count*100 + 50, keyboard->levelToY(row + 1) - 2);
            require_e(f.m_track->getNotePitchID(count++), ==, row, "bottom of keyboard row");
        }
        
        const int c_level = score->getScoreMidiConverter()->getScoreCenterCLevel();
        for (int level=c_level-8; level<c_level+8; level++)
        {
            score->addNote(count*100, count*100 + 50, score->levelToCenterY(level));
            require_e(f.m_track->getNotePitchID(count++), ==, score->getScoreMidiConverter()->levelToNote(level),
                      "center of score level");
        }
    }
    
    UNIT_TEST( TestTablatureStrings )
    {
        Fixture f;
        GuitarEditor* guitar = f.guitar();
        require_e(guitar->stringToY(0), ==, EDITOR_Y + 17,      "first string when not zoomed");
        require_e(guitar->stringToY(5), ==, EDITOR_Y + 17 + 50, "last string when not zoomed");
        require_e(guitar->getMaxYScrollInPixels(), ==, 0, "all strings fit, no scrolling");
        
        f.m_gseq->setVerticalZoom(500);
        require(guitar->getMaxYScrollInPixels() > 0, "strings don't fit anymore");
        guitar->setScrollbarPosition(1.0f);
        const int last = guitar->stringToY(5);
        require(last > EDITOR_Y and last + 25 <= EDITOR_Y + EDITOR_H, "last string can be scrolled into view");
        require_e(guitar->getStringAtY(last - 24), ==, 5, "above the last string");
        require_e(guitar->getStringAtY(last + 24), ==, 5, "below the last string");
        require_e(guitar->getStringAtY(last - 26), ==, 4, "nearer to the previous string");
        guitar->setScrollbarPosition(0.0f);
        require(guitar->stringToY(0) - 25 >= EDITOR_Y, "first string can be scrolled into view");
    }
    
    /** Without tracks, because saving them requires the main window */
    UNIT_TEST( TestSaveAndLoad )
    {
        const wxString path = wxFileName::CreateTempFileName(wxT("aria_vzoom"));
        
        OwnerPtr<GraphicalSequence> saved( new GraphicalSequence(new Sequence(NULL, NULL, NULL, NULL, false)) );
        saved->setVerticalZoom(240);
        {
            wxFileOutputStream out(path);
            saved->saveToFile(out);
        }
        
        OwnerPtr<GraphicalSequence> loaded( new GraphicalSequence(new Sequence(NULL, NULL, NULL, NULL, false)) );
        irr::io::IrrXMLReader* xml = irr::io::createIrrXMLReader( path.mb_str() );
        const bool success = loaded->readFromFile(xml);
        delete xml;
        wxRemoveFile(path);
        
        require(success, "file can be read");
        require_e(loaded->getVerticalZoomInPercent(), ==, 240, "vertical zoom is loaded");
    }
#endif
}
