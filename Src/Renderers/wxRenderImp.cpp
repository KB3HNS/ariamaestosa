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

#ifdef RENDERER_WXWIDGETS

#include "Utils.h"
#include "AriaCore.h"
#include <wx/wx.h>

#include "PreferencesData.h"
#include "Renderers/RenderAPI.h"
#include "Renderers/Drawable.h"
#include "UnitTest.h"

namespace AriaMaestosa
{
namespace AriaRender
{

    bool mode_primitives = false, mode_images = false;

void primitives()
{
    mode_primitives = true;
    mode_images = false;
}

ImageState current_state = STATE_NORMAL;
void images()
{
    mode_primitives = false;
    mode_images = true;
    current_state = STATE_NORMAL;
}

unsigned char rc = 255;
unsigned char gc = 255;
unsigned char bc = 255;
unsigned char ac = 255;
int lineWidth_i = 1;
int pointSize_i = 1;

void renderNumber(const int number, const int x, const int y)
{
    static wxString commonNumbers[] = {
                wxString(wxT("0")),
                wxString(wxT("1")),
                wxString(wxT("2")),
                wxString(wxT("3")),
                wxString(wxT("4")),
                wxString(wxT("5")),
                wxString(wxT("6")),
                wxString(wxT("7")),
                wxString(wxT("8")),
                wxString(wxT("9")),
                wxString(wxT("10")),
                wxString(wxT("11")),
                wxString(wxT("12")),
                wxString(wxT("13")),
                wxString(wxT("14")),
                wxString(wxT("15")),
                wxString(wxT("16")),
                wxString(wxT("17")),
                wxString(wxT("18")),
                wxString(wxT("19"))};
    
    if (number >= 0 and number < 20)
    {
        const wxString* number_s;
        number_s = &commonNumbers[number];
        renderNumber( number_s->mb_str(), x, y );
    }
    else
    {
        renderNumber( to_wxString(number).mb_str(), x, y );
    }
}


void renderNumber(const float number, const int x, const int y)
{
    renderNumber( to_wxString(number).mb_str(), x, y );
}

void renderNumber(const char* number, const int x, const int y)
{
    wxDCNumberRenderer* renderer = wxDCNumberRenderer::getInstance();
    renderer->bind();
    renderer->renderNumber(wxString(number, wxConvUTF8), x, y);
}

void renderString(const wxString& string, const int x, const int y, const int maxWidth)
{
    Model<wxString> model(string);
    wxDCString dcString(&model, false);
    dcString.setFont(getNoteNamesFont());
    dcString.setMaxWidth(maxWidth, false);
    dcString.bind();
    dcString.render(x, y);
}


void setImageState(const ImageState imgst)
{
    current_state = imgst;
    drawable_set_state(current_state);
}
    
void updatePen()
{
    Display::renderDC -> SetPen( wxPen( wxColour( rc, gc, bc, ac ), lineWidth_i ) );
}
void updateBrush()
{
    Display::renderDC -> SetBrush( wxBrush( wxColour( rc, gc, bc, ac )) );
}
void updateFontColor()
{
    Display::renderDC -> SetTextForeground( wxColour( rc, gc, bc, ac ) );
}

void disablePen()
{
    Display::renderDC -> SetPen( *wxTRANSPARENT_PEN );
}
void disableBrush()
{
    Display::renderDC -> SetBrush( *wxTRANSPARENT_BRUSH );
}

void color(const float r, const float g, const float b)
{
    rc = (unsigned char)(r*255);
    gc = (unsigned char)(g*255);
    bc = (unsigned char)(b*255);

    if (mode_primitives)
    {
        ac = 255;
        updatePen();
        updateBrush();
    }
    else
        updateFontColor();
}

void color(const float r, const float g, const float b, const float a)
{

    rc = (unsigned char)(r*255);
    gc = (unsigned char)(g*255);
    bc = (unsigned char)(b*255);
    ac = (unsigned char)(a*255);

    if (mode_primitives)
    {
        updatePen();
        updateBrush();
    }
    else
        updateFontColor();
}

void line(const int x1, const int y1, const int x2, const int y2)
{
    Display::renderDC -> DrawLine( x1, y1, x2, y2 );
}

void lineWidth(const int n)
{
    lineWidth_i = n;
    updatePen();
}

void lineSmooth(const bool enabled)
{

}

void point(const int x, const int y)
{
    if (pointSize_i == 1) Display::renderDC -> DrawPoint( x, y );
    else
    {
        disablePen();
        Display::renderDC -> DrawRectangle( x-pointSize_i/2, y-pointSize_i/2, pointSize_i, pointSize_i );
        updatePen();
    }
}

void pointSize(const int n)
{
    pointSize_i = n;
}

void rect(const int x1, const int y1, const int x2, const int y2)
{
    disablePen();
    Display::renderDC -> DrawRectangle( x1, y1, x2-x1, y2-y1 );
    updatePen();
}

void bordered_rect_no_start(const int x1, const int y1, const int x2, const int y2)
{
    disablePen();
    Display::renderDC -> DrawRectangle( x1, y1, x2-x1+1, y2-y1+1 );

    Display::renderDC -> SetPen( *wxBLACK_PEN );

	// right line
    Display::renderDC -> DrawLine( x2+1, y1, x2+1, y2+1 );

	// top line
    Display::renderDC -> DrawLine( x1, y1-1, x2+1, y1-1 );
	
	// bottom line
    Display::renderDC -> DrawLine( x1, y2+1, x2+1, y2+1 );

    updatePen();
}

void bordered_rect(const int x1, const int y1, const int x2, const int y2)
{

    disablePen();
    Display::renderDC -> DrawRectangle( x1, y1, x2-x1+1, y2-y1+1 );

    Display::renderDC -> SetPen( *wxBLACK_PEN );
    Display::renderDC -> DrawLine( x1, y1, x1, y2+1 );
    Display::renderDC -> DrawLine( x2+1, y1, x2+1, y2+1 );

    Display::renderDC -> DrawLine( x1+1, y1-1, x2+1, y1-1 );
    Display::renderDC -> DrawLine( x1+1, y2+1, x2+1, y2+1 );

    updatePen();
}

void hollow_rect(const int x1, const int y1, const int x2, const int y2)
{
    disableBrush();
    Display::renderDC -> DrawRectangle( x1, y1, x2-x1, y2-y1 );
    updateBrush();
}
    
void select_rect(const int x1, const int y1, const int x2, const int y2)
{
    Display::renderDC -> SetPen( *wxBLACK_PEN );
    disableBrush();
    Display::renderDC -> DrawRectangle( x1, y1, x2-x1, y2-y1 );
    updateBrush();
    updatePen();
}

void triangle(const int x1, const int y1, const int x2, const int y2, const int x3, const int y3)
{
    disablePen();
    wxPoint array[] = { wxPoint(x1, y1), wxPoint(x2, y2), wxPoint(x3, y3) };
    Display::renderDC -> DrawPolygon( 3, array );
    updatePen();
}

void arc(int center_x, int center_y, int radius_x, int radius_y, bool show_above)
{
    // An arc with no width or height (e.g. the tie between two notes less than 2 pixels apart) must not reach
    // the DC. wxGTK draws arcs by scaling the cairo context by width/height; a scale of 0 puts that context
    // in a permanent error state, and everything drawn after it, window decorations included, is lost.
    if (radius_x == 0 or radius_y == 0) return;

    Display::renderDC -> SetPen( wxPen( wxColour( rc, gc, bc, ac ), 1 ) );
    disableBrush();
    Display::renderDC -> DrawEllipticArc( center_x - radius_x, center_y - radius_y, radius_x*2, radius_y*2, 0, (show_above ? 180 : -180) );
    updateBrush();
    updatePen();
}

void quad(const int x1, const int y1,
          const int x2, const int y2,
          const int x3, const int y3,
          const int x4, const int y4)
{
    disablePen();
    wxPoint array[] = { wxPoint(x1, y1), wxPoint(x2, y2), wxPoint(x3, y3), wxPoint(x4, y4) };
    Display::renderDC -> DrawPolygon( 4, array );
    updatePen();
}

//wxDCClipper* dc_clipper = NULL;

void beginScissors(const int x, const int y, const int width, const int height)
{
    //Display::renderDC -> DestroyClippingRegion();
    Display::renderDC -> SetClippingRegion( wxPoint(x, y), wxSize(width, height));
}

void endScissors()
{
    Display::renderDC -> DestroyClippingRegion();
}

}
}

// ----------------------------------------------------------------------------------------------------------

namespace TestWxRenderImp
{
    using namespace AriaMaestosa;

    /** Renders an arc, then a rectangle, and returns whether the rectangle made it to the bitmap */
    bool canDrawAfterArc(const int radius_x, const int radius_y)
    {
        wxBitmap bitmap(100, 100);
        wxMemoryDC dc(bitmap);
        dc.SetBackground( *wxBLACK_BRUSH );
        dc.Clear();

        wxDC* previousDC = Display::renderDC;
        Display::renderDC = &dc;

        AriaRender::primitives();
        AriaRender::color(1, 0, 0);
        AriaRender::arc(50, 30, radius_x, radius_y, true);
        AriaRender::rect(10, 70, 30, 90);

        Display::renderDC = previousDC;
        dc.SelectObject(wxNullBitmap);

        return bitmap.ConvertToImage().GetRed(20, 80) == 255;
    }

    // Two tied notes that are less than 2 pixels apart give an arc with a radius of 0
    UNIT_TEST( TestEmptyArcDoesNotBreakRendering )
    {
        require(canDrawAfterArc(10, 6), "can draw after a normal arc");
        require(canDrawAfterArc(1, 6),  "can draw after a very narrow arc");
        require(canDrawAfterArc(0, 6),  "can draw after an arc with no width");
        require(canDrawAfterArc(10, 0), "can draw after an arc with no height");
    }
}

#endif
