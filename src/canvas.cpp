/*
    IndexBourne - an image editor for indexed mode
    Copyright (C) 2026  LoxoSoftware

    This program is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.

    This program is distributed in the hope that it will be useful,
    but WITHOUT ANY WARRANTY; without even the implied warranty of
    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
    GNU General Public License for more details.

    You should have received a copy of the GNU General Public License
    along with this program.  If not, see <https://www.gnu.org/licenses/>.
*/

#include "src/canvas.h"
#include "src/project.h"
#include "src/mainwindow.h"
#include <QGraphicsPixmapItem>
#include <QMessageBox>
#include <queue>
#include "algo.h"

#define CANVAS_BORDER_W                 2
#define CANVAS_HANDLE_SZ                16
#define TILECANVASX_TO_PIXEL(x)         (((x-x/(image->width()*scaling))/scaling))
#define TILECANVASY_TO_PIXEL(y)         (((y-y/(image->height()*scaling))/scaling))

extern Project* current_project;
extern MainWindow* main_window;

ImageCanvas::ImageCanvas(QScrollArea* parent, Frame* frame)
{
    setParent(parent);
    setStyleSheet("background-image: linear-gradient(to bottom, aqua, navy);");
    parent->setWidget(this);
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    parent->setWidgetResizable(true);

    if (current_layer_index >= frame->LayerCount())
        current_layer_index= 0;

    current_tool= new Tool;

    SetFrame(frame);

    Redraw();
    show();
}

void ImageCanvas::UpdateMode()
{
    if (!current_project || !this->image)
        return;

    UpdateCurrentTool();
    setCursor(Qt::ArrowCursor);

    rect_selection= GetSelectionBoundaries().normalized();
    if (rect_selection.size() == QSize(0,0))
    {
        main_window->UpdateTransformStatus(false);
        return;
    }
    main_window->UpdateTransformStatus(true);

    if (current_tool->type == Tool_Transform)
    {
        if (floating_layer.isNull())
            TransferToFloatingLayer(false);
    }
    else if (current_tool->type & (Tool_RectSelect | Tool_FloodSelect | Tool_PencilSelect))
        DiscardFloatingLayer(true);
    else
        ApplyFloatingLayer(current_tool->opaque_apply_mode);

    Redraw();
}

void ImageCanvas::UpdateCurrentTool() { *current_tool= current_project->CurrentTool(); }

void ImageCanvas::TransferToFloatingLayer(bool keep, QImage* src, QImage* mask, QRect src_rect)
{
    if (!src) src= this->image;
    if (!mask) mask= &selection;
    if (src_rect.isNull()) src_rect= GetSelectionBoundaries().normalized();
    if (mask != &selection)
        UpdateSelectionContentWithImage(*mask);
    rect_selection= src_rect;
    if (rect_selection.size() == QSize(0,0))
    {
        main_window->UpdateTransformStatus(false);
        return;
    }
    main_window->UpdateTransformStatus(true);

    floating_layer= src->copy(rect_selection);

    if (!keep)
    {
        current_frame->PushNewSnapshot(new UndoSnapshot(Undocmd_DiffImage, current_layer_index, current_layer));
        is_transfer_source_moved= true;
    }
    else
        is_transfer_source_moved= false;

    //Mask out pixels which are not selected
    for (int iy=0; iy<floating_layer.height(); iy++)
    {
        if (iy+rect_selection.y() < 0 || iy+rect_selection.y() >= src->height())
            continue;

        uint8_t* sl_dest= floating_layer.scanLine(iy);
        uint8_t* sl_src= src->scanLine(iy+rect_selection.y());
        uint8_t* sl_sel= mask->scanLine(iy+rect_selection.y());

        for (int ix=0; ix<floating_layer.width(); ix++)
        {
            if (ix+rect_selection.x() < 0 || ix+rect_selection.x() >= src->width())
                continue;

            if (!sl_sel[ix+rect_selection.x()])
                sl_dest[ix]= 0;
            else if (!keep)
                sl_src[ix+rect_selection.x()]= 0;
        }
    }
}

void ImageCanvas::ApplyFloatingLayer(bool opaque, bool record)
{
    if (floating_layer.isNull() || selection.isNull() || rect_selection.isNull() || !this->image)
    {
        DiscardFloatingLayer();
        return;
    }

    for (int iy=0; iy<floating_layer.height(); iy++)
    {
        if (iy+rect_selection.y() < 0 || iy+rect_selection.y() >= this->image->height())
            continue;

        uint8_t* sl_src= floating_layer.scanLine(iy);
        uint8_t* sl_mask= selection.scanLine(iy+rect_selection.y());
        uint8_t* sl_dest= this->image->scanLine(iy+rect_selection.y());

        for (int ix=0; ix<floating_layer.width(); ix++)
        {
            if (ix+rect_selection.x() < 0 || ix+rect_selection.x() >= this->image->width())
                continue;

            if ((sl_src[ix] && !opaque || opaque) && sl_mask[ix+rect_selection.x()])
                sl_dest[ix+rect_selection.x()]= sl_src[ix];
        }
    }

    DiscardFloatingLayer();

    if (record && current_project)
        current_project->CurrentFrame()->PushNewSnapshot(
            new UndoSnapshot(Undocmd_DiffImage, current_layer_index, current_layer));
}

void ImageCanvas::DiscardFloatingLayer(bool keep_selection, bool auto_undo)
{
    if (main_window)
        main_window->UpdateTransformStatus(false);

    floating_layer= QImage();
    selection_old= QImage();
    floating_layer_old= QImage();

    if (!keep_selection)
    {
        selection.fill(0);
        rect_selection= QRect();
    }

    if (auto_undo && is_transfer_source_moved)
        current_frame->Undo();

    Redraw();
}

void ImageCanvas::CopySelected()
{
    QRect temp_rect_selection= GetSelectionBoundaries().normalized();
    if (temp_rect_selection.size() == QSize(0,0))
        return;

    if (current_tool->type != Tool_Transform)
    {
        //Take content from project layer
        clipboard_image= this->image->copy(temp_rect_selection);
        clipboard_mask= selection.copy(temp_rect_selection);
    }
    else
    {
        //Take content from floating layer
        clipboard_image= floating_layer;
        clipboard_mask= selection.copy(temp_rect_selection);
    }

    //Mask out pixels which are not selected
    for (int iy=0; iy<clipboard_image.height(); iy++)
    {
        if (iy+temp_rect_selection.y() < 0 || iy+temp_rect_selection.y() >= this->image->height())
            continue;

        uint8_t* sl_dest= clipboard_image.scanLine(iy);
        uint8_t* sl_sel= selection.scanLine(iy+temp_rect_selection.y());

        for (int ix=0; ix<clipboard_image.width(); ix++)
        {
            if (ix+temp_rect_selection.x() < 0 || ix+temp_rect_selection.x() >= this->image->width())
                continue;

            if (!sl_sel[ix+temp_rect_selection.x()])
                sl_dest[ix]= 0;
        }
    }
}

void ImageCanvas::Paste()
{
    if (clipboard_image.isNull() || clipboard_mask.isNull())
        return;

    ApplyFloatingLayer();
    TransferToFloatingLayer(true, &clipboard_image, &clipboard_mask, clipboard_image.rect());
    current_project->SetCurrentToolType(Tool_Transform);

    Redraw();
}

void ImageCanvas::Redraw()
{
    if (!image)
        return;

    QPoint old_pos= this->pos();

    scene.clear();

    if(scaling != scaling_old)
    {
        setMinimumSize(image->width()*scaling,
                       image->height()*scaling);
        setMaximumSize(this->minimumSize());
        scene.setSceneRect(this->rect());
        setGeometry(old_pos.x(), old_pos.y(), width(), height());
    }
    // int scaling_delta= scaling-scaling_old;
    // if (scaling_delta>0)
    //     setGeometry(old_pos.x()*(scaling_delta+1), old_pos.y()*(scaling_delta+1),
    //                 width(), height());
    // if (scaling_delta<0)
    //     setGeometry(old_pos.x()*(scaling_delta-1), old_pos.y()*(scaling_delta-1),
    //                 width(), height());

    QPixmap pix;
    QGraphicsPixmapItem* item;

    //Draw each layer
    for (int il=0; il<current_frame->LayerCount(); il++)
    {
        if (!current_project->LayerInfo(il)->visible)
        {
            if (il) continue;
            else
            {
                QImage voidimg= QImage(current_frame->ImageSize(), QImage::Format_Indexed8);
                voidimg.setColorTable(current_project->Palette());
                voidimg.fill(0);
                pix= QPixmap::fromImage(voidimg);
            }
        }
        else
            pix= QPixmap::fromImage(*current_frame->LayerAt(il));
        // if (il == current_layer_index && floating_layer != QImage())
        // {
        //     QImage tempmask= floating_layer.copy(image->rect());
        //     pix.setMask(QBitmap::fromImage(tempmask.createMaskFromColor(0)));
        // }
        item= new QGraphicsPixmapItem(pix);
        item->setScale(scaling);
        scene.addItem(item);

        //Draw floating layer
        if (il == current_layer_index && floating_layer != QImage())
        {
            QImage tfl= floating_layer;
#if QT_VERSION_MAJOR > 5
            tfl.setColorTable(current_frame->LayerAt(current_tool->opaque_apply_mode? 0 : current_layer_index)->colorTable());
#else
            tfl.setColorTable(current_frame->LayerAt(current_layer_index)->colorTable());
#endif
            pix= QPixmap::fromImage(tfl);
#if QT_VERSION_MAJOR > 5
            QBitmap mask= QBitmap::fromImage(selection.copy(rect_selection).createMaskFromColor(0));
            pix.setMask(mask);
#endif
            item= new QGraphicsPixmapItem(pix);
            item->setOffset(rect_selection.x(), rect_selection.y());
            item->setScale(scaling);
            scene.addItem(item);
        }
    }

    //Draw selection region
    if (current_tool)
    if (current_tool->type != Tool_Transform)
    {
        pix= QPixmap::fromImage(this->selection);
        item= new QGraphicsPixmapItem(pix);
        item->setScale(scaling);
        scene.addItem(item);
    }

    this->repaint();
    scaling_old= scaling;
}

void ImageCanvas::PaintGrid(QPainter* painter)
{
    QPen pen_tg_out= QPen(QColor(0,0,0, IsRectSelection() ? 128 : 255));
    pen_tg_out.setWidth(3);
    QPen pen_tg_in= QPen(QColor(255,255,255, IsRectSelection() ? 128 : 255));
    pen_tg_in.setWidth(1);
    QPen pen_pg= QPen(QColor(1,1,1));
    pen_pg.setWidth(1);

    if (show_pixelgrid && scaling > 4)
    {
        painter->setPen(pen_pg);
        for (int iy=0; iy<height(); iy+=scaling)
            //Horizontal lines
            painter->drawLine(QLineF(0, iy, width(), iy));
        for (int ix=0; ix<width(); ix+=scaling)
            //Vertical lines
            painter->drawLine(QLineF(ix, 0, ix, height()));
    }
    if (show_tilegrid)
    {
        for (int iy=0; iy<height(); iy+=tilegrid_size.height()*scaling)
        {
            //Horizontal lines
            painter->setPen(pen_tg_out);
            painter->drawLine(QLineF(0, iy, width(), iy));
            painter->setPen(pen_tg_in);
            painter->drawLine(QLineF(0, iy, width(), iy));
        }
        for (int ix=0; ix<width(); ix+=tilegrid_size.width()*scaling)
        {
            //Vertical lines
            painter->setPen(pen_tg_out);
            painter->drawLine(QLineF(ix, 0, ix, height()));
            painter->setPen(pen_tg_in);
            painter->drawLine(QLineF(ix, 0, ix, height()));
        }
    }
}

void ImageCanvas::PaintTempSelection(QPainter* painter)
{
    if (!IsRectSelection())
        return;

    QPen pen_sel_out;
    QPen pen_sel_in;
    QRect sel_rect= QRect(
        rect_selection.x()*scaling, rect_selection.y()*scaling,
        rect_selection.width()*scaling, rect_selection.height()*scaling );
    QPoint corners_pt[3][3];

    for (int iy=0; iy<3; iy++) for (int ix=0; ix<3; ix++)
        corners_pt[iy][ix]= QPoint(sel_rect.x()+sel_rect.width()*ix/2-CANVAS_HANDLE_SZ/2, sel_rect.y()+sel_rect.height()*iy/2-CANVAS_HANDLE_SZ/2);

    switch (current_tool->type)
    {
    case Tool_RectSelect:
        //Temporary selection overlay
        pen_sel_out.setWidth(3);
        pen_sel_in.setWidth(1);
        pen_sel_out.setColor(QColor(32,32,0,255));
        pen_sel_in.setColor(QColor(255,255,0,255));
        pen_sel_in.setStyle(Qt::DashLine);
        painter->setPen(pen_sel_out);
        painter->drawRect(sel_rect);
        painter->setPen(pen_sel_in);
        painter->drawRect(sel_rect);
        break;
    case Tool_Transform:
        //Selection UI in transform tool
        //  Perimeter
        pen_sel_out.setWidth(3);
        pen_sel_in.setWidth(1);
        pen_sel_out.setColor(QColor(0,32,32,255));
        pen_sel_in.setColor(QColor(0,255,255,255));
        pen_sel_in.setStyle(Qt::SolidLine);
        painter->setPen(pen_sel_out);
        painter->drawRect(sel_rect);
        painter->setPen(pen_sel_in);
        painter->drawRect(sel_rect);
        //  Size handles
        pen_sel_out.setWidth(3);
        pen_sel_in.setWidth(1);
        pen_sel_out.setColor(QColor(0,32,32,255));
        pen_sel_in.setColor(QColor(192,192,192,255));
        pen_sel_in.setStyle(Qt::SolidLine);
        for (int iy= transform_mode==TransMode_KeepAspectRatio? 2:0; iy<3; iy++)
            for (int ix= transform_mode==TransMode_KeepAspectRatio? 2:0; ix<3; ix++)
        {
            painter->setPen(pen_sel_out);
            painter->drawRect(QRect(corners_pt[iy][ix], QSize(CANVAS_HANDLE_SZ, CANVAS_HANDLE_SZ)));
            painter->setPen(pen_sel_in);
            painter->drawRect(QRect(corners_pt[iy][ix], QSize(CANVAS_HANDLE_SZ, CANVAS_HANDLE_SZ)));
        }
        break;
    default:
        return;
    }
}

// void ImageCanvas::SetImage(QImage* image)
// {
//     this->image= image;
//     Redraw();
// }

void ImageCanvas::SetFrame(Frame* frame)
{
    if (!frame)
    {
        this->image= nullptr;
        return;
    }
    if (frame->LayerCount() <= 0)
        frame->InsertLayer(false);

    if (current_layer_index >= frame->LayerCount())
        current_layer_index= 0;

    this->current_layer= frame->LayerAt(current_layer_index);
    this->image= current_layer;
    this->selection= QImage(frame->ImageSize(), QImage::Format_Indexed8);
    this->selection.setColorTable(selection_palette);
    this->current_frame= frame;
    DiscardFloatingLayer();
}

void ImageCanvas::SetCurrentLayerIndex(int index)
{
    this->current_layer= current_frame->LayerAt(index);
    this->image= current_layer;
    this->current_layer_index= index;
}

void ImageCanvas::ZoomIn()
{
    if (scaling < max_scaling)
    {
        scaling++;
        Redraw();
    }
}

void ImageCanvas::ZoomOut()
{
    if (scaling > 1)
    {
        scaling--;
        Redraw();
    }
}

void ImageCanvas::Plot(QImage* dest, int x, int y, int color, int radius)
{   
    for (int iy=-radius/2.f; iy<radius/2.f; iy++)
        for (int ix=-radius/2.f; ix<radius/2.f; ix++)
        {
            if (x+ix < 0 || x+ix >= dest->width()
                || y+iy < 0 || y+iy >= dest->height())
                continue;
            dest->setPixel(x+ix, y+iy, color);
        }
}

void ImageCanvas::PlotSelection(int x, int y, bool include, int radius)
{
    for (int iy=-radius/2.f; iy<radius/2.f; iy++)
        for (int ix=-radius/2.f; ix<radius/2.f; ix++)
        {
            if (x+ix < 0 || x+ix >= image->width()
                || y+iy < 0 || y+iy >= image->height())
                continue;
            if (include)
                selection.setPixel(x+ix, y+iy, ((x+y+ix+iy)&1)+1);
            else
                selection.setPixel(x+ix, y+iy, 0);
        }
}

void ImageCanvas::DrawPencil(QPoint pos, bool primary)
{
    int pixx= TILECANVASX_TO_PIXEL(pos.x());
    int pixy= TILECANVASY_TO_PIXEL(pos.y());

    Plot(image, pixx, pixy, PenColorIndex(primary), PenSize(primary));

    Redraw();
}

void ImageCanvas::DrawSelectionPencil(QPoint pos, bool include)
{
    int tilex= TILECANVASX_TO_PIXEL(pos.x());
    int tiley= TILECANVASY_TO_PIXEL(pos.y());

    PlotSelection(tilex, tiley, include, include ? current_tool->diameter_b : current_tool->diameter_a);

    Redraw();
}

void ImageCanvas::SetupTempLine(QPoint pos_a, QPoint pos_b, bool primary)
{
    int dx= pos_b.x()-pos_a.x();
    int dy= pos_b.y()-pos_a.y();

    QRect raster_rect= QRect(pos_a, pos_b).normalized();
    QLine line= QLine(raster_rect.topLeft(), raster_rect.bottomRight());
    raster_rect.adjust(-PenSize(primary)/2, -PenSize(primary)/2, PenSize(primary)/2+1, PenSize(primary)/2+1);

    DiscardFloatingLayer(true);
    QImage line_raster= QImage(raster_rect.size(), QImage::Format_Indexed8);
    line_raster.setColorTable(current_project->Palette());
    line_raster.fill(0);
    selection.fill(0);
    floating_layer= line_raster; //Floating layer has to be set up before being filled

    //Draw line using Bresenham's algorithm
    int dx_n= line.p2().x() - line.p1().x(); //NOTE: Normalized points
    int dy_n= line.p2().y() - line.p1().y(); //        " "

    if (dx_n >= dy_n)
    {
        int d = 2 * dy_n - dx_n;

        for (int ix = line.p1().x(),
                 iy = line.p1().y();
             ix <= line.p2().x();
             ix++)
        {
            Plot(&line_raster, ix-line.p1().x(), iy-line.p1().y(),
                 1, PenSize(primary));

            if (d < 0)
                d += 2*dy_n;
            else
                d += 2*(dy_n-dx_n),
                iy++;
        }
    }
    else
    {
        int d = 2 * dx_n - dy_n;

        for (int ix = line.p1().x(),
                 iy = line.p1().y();
             iy <= line.p2().y();
             iy++)
        {
            Plot(&line_raster, ix-line.p1().x(), iy-line.p1().y(),
                 1, PenSize(primary));

            if (d < 0)
                d += 2*dx_n;
            else
                d += 2*(dx_n-dy_n),
                ix++;
        }
    }

    //Flip the final image based on the angle of the vector

#if QT_VERSION >= QT_VERSION_CHECK(6, 9, 0)
    if (dx<0)
        line_raster.flip(Qt::Horizontal);
    if (dy<0)
        line_raster.flip(Qt::Vertical);
#else
    line_raster= line_raster.mirrored(dx<0, dy<0);
#endif

    UpdateSelectionContentWithImage(line_raster);
    rect_selection= raster_rect;
    FillSelection(PenColorIndex(primary));
}

void ImageCanvas::PickColor(QPoint pos, bool primary)
{
    int pixx= TILECANVASX_TO_PIXEL(pos.x());
    int pixy= TILECANVASY_TO_PIXEL(pos.y());

    if (pixx < 0 || pixx >= image->width()
        || pixy < 0 || pixy >= image->height())
        return;

    int color_picked= 0, tcol;
    for (int il=0; il<current_frame->LayerCount(); il++)
    {
        if (!current_project->LayerInfo(il)->visible)
            continue;

        tcol= current_frame->LayerAt(il)->pixelIndex(pixx, pixy);
        if (tcol)
            color_picked= tcol;
    }

    if (primary)
        current_project->SetPaltableAPosition(QPoint(color_picked%PALETTE_W, color_picked/PALETTE_W));
    else
        current_project->SetPaltableBPosition(QPoint(color_picked%PALETTE_W, color_picked/PALETTE_W));
}

void ImageCanvas::RectangleSelect(QRect rect, bool include)
{
    for (int iy=rect.y(); iy<=rect.bottom(); iy++)
        for (int ix=rect.x(); ix<=rect.right(); ix++)
        {
            if (!current_tool->fill)
            {
                if (ix>rect.x() && ix<rect.right()
                    && !(iy==rect.y() || iy==rect.bottom()))
                    continue;
                PlotSelection(ix, iy, include, PenSize());
            }
            else
                PlotSelection(ix, iy, include, 1);
        }

    Redraw();
}

QImage ImageCanvas::GetFloodMap(QImage img, QPoint pos)
{
    using namespace std;

    QImage result= QImage(img.size(), QImage::Format_Indexed8);
    result.setColorTable((palette_t){0,1});
    result.fill(0);

    int old_color = img.pixelIndex(pos.x(), pos.y());
    int new_color = (old_color+1)&0xFF;
    vector<pair<int, int>> dir = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
    queue<pair<int, int>> q;

    if (old_color == new_color)
        return result;

    q.push({pos.x(), pos.y()});

    // Change the color of the starting pixel
    img.setPixel(pos.x(), pos.y(), new_color);
    result.setPixel(pos.x(), pos.y(), 1);

    // Perform Breadth-First Search
    while (!q.empty())
    {
        pair<int, int> front = q.front();
        int x = front.first, y = front.second;
        q.pop();

        // Traverse all 4 directions
        for (pair<int, int>& it : dir)
        {
            int nx = x + it.first;
            int ny = y + it.second;

            // Check boundary conditions and color match
            if (nx >= 0 && nx < img.width() &&
                ny >= 0 && ny < img.height() &&
                img.pixelIndex(nx, ny) == old_color)
            {
                img.setPixel(nx, ny, new_color);
                result.setPixel(nx, ny, 1);
                q.push({nx, ny});
            }
        }
    }

    return result;
}

void ImageCanvas::FloodSelect(QPoint pos)
{
    int pixx= TILECANVASX_TO_PIXEL(pos.x());
    int pixy= TILECANVASY_TO_PIXEL(pos.y());

    QImage result= GetFloodMap(*this->image, QPoint(pixx, pixy));

    for (int iy=0; iy<selection.height(); iy++)
    {
        uint8_t* sl_mask= result.scanLine(iy);

        for (int ix=0; ix<selection.width(); ix++)
            if (sl_mask[ix])
                PlotSelection(ix, iy, true);
    }

    Redraw();
}

void ImageCanvas::EllipseSelect(QRect rect, bool centered, bool include)
{
    selection.fill(0);
    int x1= TILECANVASX_TO_PIXEL(rect.left()), y1= TILECANVASY_TO_PIXEL(rect.top());
    int x2= TILECANVASX_TO_PIXEL(rect.right()), y2= TILECANVASY_TO_PIXEL(rect.bottom());
    int w= abs(x2-x1), h= abs(y2-y1);

    int pensz= current_tool->fill? 1 : PenSize(include);

    if (!centered)
        DrawEllipseSelection(x1+pensz/2, y1+pensz/2, x2, y2,
                             current_tool->fill, include, pensz);
    else
        DrawEllipseSelection(x1-w+pensz/2, y1-h+pensz/2, x1+w, y1+h,
                             current_tool->fill, include, pensz);

    Redraw();
}

void ImageCanvas::FillSelection(int color)
{
    if (( current_tool->type == Tool_Transform ||
         current_tool->type == Tool_Line )
         && !floating_layer.isNull())
        //Fill only the floating layer being transformed (non destructive)
        for (int iy=0; iy<rect_selection.height(); iy++)
        {
            uint8_t* sl_mask= selection.scanLine(iy+rect_selection.y());
            uint8_t* sl_dest= floating_layer.scanLine(iy);

            for (int ix=0; ix<rect_selection.width(); ix++)
                if (sl_mask[ix+rect_selection.x()])
                    sl_dest[ix]= color;
        }
    else
    {
        //Fall back to filling the actual layer
        for (int iy=0; iy<selection.height(); iy++)
        {
            uint8_t* sl_mask= selection.scanLine(iy);
            uint8_t* sl_dest= this->image->scanLine(iy);

            for (int ix=0; ix<selection.width(); ix++)
                if (sl_mask[ix])
                    sl_dest[ix]= color;
        }

        current_frame->PushNewSnapshot(new UndoSnapshot(Undocmd_DiffImage, current_layer_index, current_layer));
        UpdateMode();
    }

    Redraw();
}

void ImageCanvas::FlipSelection(bool horizontal, bool vertical)
{
    QImage* dest= this->image;
    if (current_tool->type == Tool_Transform && !floating_layer.isNull())
        //Flip only the floating layer being transformed (non destructive)
        dest= &floating_layer;
    else
        UpdateMode();

    selection_old= selection.copy(rect_selection);

#if QT_VERSION >= QT_VERSION_CHECK(6, 9, 0)
    if (horizontal)
    {
        dest->flip(Qt::Horizontal);
        selection_old.flip(Qt::Horizontal);
    }
    if (vertical)
    {
        dest->flip(Qt::Vertical);
        selection_old.flip(Qt::Vertical);
    }
#else
    *dest= dest->mirrored(horizontal, vertical);
    selection_old= selection_old.mirrored(horizontal, vertical);
#endif

    if (dest == &floating_layer)
    {
        selection.fill(0);
        UpdateSelectionContentWithImage(selection_old);
        floating_layer_old= floating_layer;
    }
    if (dest == this->image)
    {
        current_frame->PushNewSnapshot(new UndoSnapshot(Undocmd_DiffImage, current_layer_index, current_layer));
        UpdateMode();
    }

    Redraw();
}

void ImageCanvas::InvertSelectionRegion()
{
    for (int iy=0; iy<selection.height(); iy++)
    {
        uint8_t* sl= selection.scanLine(iy);

        for (int ix=0; ix<selection.width(); ix++)
            PlotSelection(ix, iy, !sl[ix], 1);
    }

    Redraw();
}

QRect ImageCanvas::GetSelectionBoundaries()
{
    QPoint min_start= QPoint(999999, 999999);
    QPoint max_end= QPoint(0, 0);
    bool is_selected= false;

    for (int iy=0; iy<selection.height(); iy++)
    {
        uint8_t* sl= selection.scanLine(iy);

        for (int ix=0; ix<selection.width(); ix++)
        {
            if (sl[ix] == 0)
                continue;

            is_selected= true;

            if (ix < min_start.x())
                min_start.setX(ix);
            if (iy < min_start.y())
                min_start.setY(iy);
            if (ix > max_end.x())
                max_end.setX(ix);
            if (iy > max_end.y())
                max_end.setY(iy);
        }
    }

    if (is_selected)
        return QRect(min_start, max_end);
    else
        return QRect(0,0,0,0);
}

void ImageCanvas::FloatLayerBeginTransform()
{
    //Invalidate old floating layer contents
    if (selection_old.isNull() || floating_layer_old.isNull())
    {
        selection_old= selection.copy(rect_selection);
        floating_layer_old= floating_layer;
    }
}

void ImageCanvas::SetFloatLayerRect(QRect rect)
{
    if (rect_selection.size() == QSize(0,0) || floating_layer.isNull())
        return;

    FloatLayerBeginTransform();

    QImage selection_scaled= selection_old;

    //Scale content if needed
    if (rect.size() != floating_layer_old.size())
    {
        QSize new_size;
        if (current_tool->force_integer_scale)
        {
            new_size= QSize(floating_layer_old.width()*(int)(rect.width()/floating_layer_old.width()),
                             floating_layer_old.height()*(int)(rect.height()/floating_layer_old.height()));
            if (new_size.width() <= 0)
                new_size.setWidth(floating_layer_old.width());
            if (new_size.height() <= 0)
                new_size.setHeight(floating_layer_old.height());
        }
        else
            new_size= rect.size();
        //NOTE: The copy operations below are tecnically redundant, but Qt would complain otherwise
        floating_layer= floating_layer_old.scaled(new_size).copy(QRect(0, 0, rect.width(), rect.height()));
        selection_scaled= selection_old.scaled(new_size).copy(QRect(0, 0, rect.width(), rect.height()));
    }
    else
    {
        floating_layer= floating_layer_old.copy(QRect(0, 0, rect.width(), rect.height()));
        selection_scaled= selection_old.copy(QRect(0, 0, rect.width(), rect.height()));
    }

    //Update the geometry
    rect_selection= rect;

    //Update the selection area to reflect the new image
    selection.fill(0);
    UpdateSelectionContentWithImage(selection_scaled);

    Redraw();
}

void ImageCanvas::mousePressEvent(QMouseEvent* event)
{
    //event->accept();

    UpdateCurrentTool();

    mouse_down_button= event->button();
    mouse_last_pos= event->pos();
#if QT_VERSION_MAJOR > 5
    if (!event->globalPosition().isNull())
        mouse_last_global_pos= event->globalPosition();
#else
    if (!event->globalPos().isNull())
        mouse_last_global_pos= event->globalPos();
#endif

    if (mouse_down_button == Qt::MiddleButton)
        this->setCursor(Qt::ClosedHandCursor);

    if (event->modifiers()& Qt::ControlModifier)
    {
        switch(current_tool->type)
        {
        case Tool_Pencil:
            //Quick color picker
            if (mouse_down_button & (Qt::LeftButton | Qt::RightButton))
                PickColor(event->pos(), mouse_down_button == Qt::LeftButton);
            break;
        default:
            break;
        }
    }
    else
    {
        switch (current_tool->type)
        {
        case Tool_Pencil:
        case Tool_Line:
            if (mouse_down_button == Qt::MiddleButton)
                break;
            current_project->CurrentFrame()->PushNewSnapshot(new UndoSnapshot(Undocmd_DiffImage, current_layer_index, current_layer));
            mouseMoveEvent(event);
            break;
        case Tool_FloodSelect:
            if (mouse_down_button == Qt::MiddleButton)
                break;
            selection.fill(0);
            FloodSelect(event->pos());
            break;
        default:
            mouseMoveEvent(event);
            break;
        }
    }

    if (rect_selection.size() == QSize(0,0) && current_tool->type == Tool_Transform)
    {
        RectangleSelect(image->rect(), true);
        UpdateMode();
    }

    mouse_has_moved= false;
}

void ImageCanvas::mouseReleaseEvent(QMouseEvent* event)
{
    if (mouse_down_button & (Qt::LeftButton | Qt::RightButton))
    {
        switch (current_tool->type)
        {
        case Tool_Line:
            ApplyFloatingLayer(true, false);
            break;
        case Tool_RectSelect:
            if (!(event->modifiers()&Qt::ControlModifier))
                //Hold CTRL to select multiple regions
                selection.fill(0);
            RectangleSelect(rect_selection, event->button()&Qt::LeftButton);
            if (!( event->modifiers()&Qt::ControlModifier || event->modifiers()&Qt::ShiftModifier ))
                current_project->SetCurrentToolType(Tool_Transform);
            break;
        default:
            break;
        }
    }

    if (mouse_down_button == Qt::MiddleButton)
        this->setCursor(Qt::ArrowCursor);

    mouse_down_button= Qt::NoButton;
    mouse_has_moved= false;
}

void ImageCanvas::mouseMoveEvent(QMouseEvent* event)
{
    QPoint event_gpos;

    mouse_current_pos= event->position();

    if (invalidate_last_mouse_pos)
    {
        mouse_last_pos= event->pos();
        invalidate_last_mouse_pos= false;
    }

#if QT_VERSION_MAJOR > 5
    if (!event->globalPosition().isNull())
        event_gpos= event->globalPosition().toPoint();
    else
        event_gpos= mouse_last_global_pos.toPoint();
#else
    if (!event->globalPos().isNull())
        event_gpos= event->globalPos();
    else
        event_gpos= mouse_last_global_pos.toPoint();
#endif

    QPoint canvas_mouse_pos= QPoint(
        TILECANVASX_TO_PIXEL(event->pos().x()), TILECANVASY_TO_PIXEL(event->pos().y()));
    QPoint canvas_mouse_last_pos= QPoint(
        TILECANVASX_TO_PIXEL(mouse_last_pos.x()), TILECANVASY_TO_PIXEL(mouse_last_pos.y()));

    if (mouse_down_button & (Qt::LeftButton | Qt::RightButton))
    {
        bool is_primary= (mouse_down_button == Qt::LeftButton);

        switch(current_tool->type)
        {
        case Tool_Pencil:
            DrawPencil(event->pos(), is_primary);
            break;
        case Tool_Eyedropper:
            PickColor(event->pos(), is_primary);
            break;
        case Tool_PencilSelect:
            DrawSelectionPencil(event->pos(), is_primary);
            break;
        case Tool_RectSelect:
            rect_selection.setTopLeft(canvas_mouse_last_pos);
            rect_selection.setWidth(TILECANVASX_TO_PIXEL(event->pos().x())-rect_selection.x());
            rect_selection.setHeight(TILECANVASY_TO_PIXEL(event->pos().y())-rect_selection.y());
            this->repaint();
            break;
        case Tool_Line:
            //QMessageBox::information(this, "deb", "line");
            SetupTempLine(canvas_mouse_last_pos, canvas_mouse_pos, is_primary);
            Redraw();
            break;
        case Tool_EllipseSelect:
            EllipseSelect(QRect(mouse_last_pos.toPoint(), event->pos()), event->modifiers()& Qt::ShiftModifier, is_primary);
            Redraw();
            break;
        default:
            break;
        }
    }

    if (current_tool->type == Tool_Transform)
    {
        QRect sel_rect= QRect(
            rect_selection.x()*scaling, rect_selection.y()*scaling,
            rect_selection.width()*scaling, rect_selection.height()*scaling );

        if (event->modifiers()& Qt::ShiftModifier)
            transform_mode= TransMode_KeepAspectRatio;

        if (mouse_down_button == Qt::NoButton)
        {
            if (!(event->modifiers()& Qt::ShiftModifier))
            {
                if (sel_rect.contains(event->pos().x(), event->pos().y()))
                {
                    this->setCursor(Qt::SizeAllCursor);
                    transform_mode= TransMode_Move;
                }
                else
                {
                    this->setCursor(Qt::ArrowCursor);
                    transform_mode= TransMode_None;
                }
            }

            for (int iy=0; iy<3; iy++) for (int ix=0; ix<3; ix++)
            {
                QPoint corner_pt= QPoint(sel_rect.x()+sel_rect.width()*ix/2-CANVAS_HANDLE_SZ/2, sel_rect.y()+sel_rect.height()*iy/2-CANVAS_HANDLE_SZ/2);
                QRect corner_rect= QRect(corner_pt, QSize(CANVAS_HANDLE_SZ, CANVAS_HANDLE_SZ));
                if (corner_rect.contains(event->pos().x(), event->pos().y()))
                {
                    if (transform_mode == TransMode_KeepAspectRatio)
                    {
                        if (iy==2 && ix==2)
                            this->setCursor(Qt::SizeFDiagCursor);
                        else
                            continue;
                    }
                    else if ((iy==0 && ix==2) || (iy==2 && ix==0))
                    {
                        this->setCursor(Qt::SizeBDiagCursor);
                        transform_mode= TransMode_AllAxis;
                    }
                    else if ((iy==2 && ix==2) || (iy==0 && ix==0))
                    {
                        this->setCursor(Qt::SizeFDiagCursor);
                        transform_mode= TransMode_AllAxis;
                    }
                    else if ((iy==0 && ix==1) || (iy==2 && ix==1))
                    {
                        this->setCursor(Qt::SizeVerCursor);
                        transform_mode= TransMode_Vertical;
                    }
                    else if ((iy==1 && ix==0) || (iy==1 && ix==2))
                    {
                        this->setCursor(Qt::SizeHorCursor);
                        transform_mode= TransMode_Horizontal;
                    }

                    transform_grabbing_right= ix>1;
                    transform_grabbing_bottom= iy>1;
                }
            }
        }

        if (mouse_down_button == Qt::LeftButton)
        {
            //Transform tool actions
            switch (transform_mode)
            {
            case TransMode_Move:
                MoveFloatLayerToMouse(event_gpos);
                break;
            case TransMode_AllAxis: case TransMode_Horizontal: case TransMode_Vertical: case TransMode_KeepAspectRatio:
                ResizeFloatLayerToMouse(event_gpos);
                break;
            default:
                break;
            }
        }
    }

    if (mouse_down_button == Qt::MiddleButton)
    {
        PanToMouse(event_gpos);
    }
}

void ImageCanvas::wheelEvent(QWheelEvent* event)
{
    if (event->modifiers()& Qt::ControlModifier)
    {
        if (event->angleDelta().y() >= 15)
        {
            ZoomIn();
        }
        if (event->angleDelta().y() <= -15)
        {
            ZoomOut();
        }
    }
}

void ImageCanvas::paintEvent(QPaintEvent* event)
{
    QPainter painter= QPainter(this);
    scene.render(&painter);
    PaintGrid(&painter);
    PaintTempSelection(&painter);
}

void ImageCanvas::keyPressEvent(QKeyEvent* event)
{
    QMouseEvent* tmevent= nullptr;

    switch(event->key())
    {
    case Qt::Key_Up:
        if (event->modifiers()& Qt::ControlModifier)
            SetFloatLayerRect(FloatLayerRect().adjusted(0,0,0,-1));
        else
            SetFloatLayerRect(FloatLayerRect().translated(0,-1));
        break;
    case Qt::Key_Down:
        if (event->modifiers()& Qt::ControlModifier)
            SetFloatLayerRect(FloatLayerRect().adjusted(0,0,0,1));
        else
            SetFloatLayerRect(FloatLayerRect().translated(0,1));
        break;
    case Qt::Key_Left:
        if (event->modifiers()& Qt::ControlModifier)
            SetFloatLayerRect(FloatLayerRect().adjusted(0,0,-1,0));
        else
            SetFloatLayerRect(FloatLayerRect().translated(-1,0));
        break;
    case Qt::Key_Right:
        if (event->modifiers()& Qt::ControlModifier)
            SetFloatLayerRect(FloatLayerRect().adjusted(0,0,1,0));
        else
            SetFloatLayerRect(FloatLayerRect().translated(1,0));
        break;
    case Qt::Key_Shift:
        switch (current_tool->type)
        {
        case Tool_Transform:
            tmevent= new QMouseEvent(QEvent::MouseMove, QPoint(), QPoint(), Qt::NoButton, Qt::NoButton, Qt::ShiftModifier);
            mouseMoveEvent(tmevent);
            Redraw();
            break;
        case Tool_EllipseSelect:
            invalidate_last_mouse_pos= true;
            break;
        default:
            break;
        }
        break;
    default:
        event->ignore();
        return;
    }

    if (tmevent)
        delete tmevent;
}

void ImageCanvas::keyReleaseEvent(QKeyEvent* event)
{
    QMouseEvent* tmevent= nullptr;

    switch(event->key())
    {
    case Qt::Key_Shift:
        if (current_tool->type != Tool_Transform)
            break;
        tmevent= new QMouseEvent(QEvent::MouseMove, QPoint(), QPoint(), Qt::NoButton, Qt::NoButton, Qt::NoModifier);
        mouseMoveEvent(tmevent);
        transform_mode= TransMode_AllAxis;
        Redraw();
        break;
    default:
        event->ignore();
        break;
    }

    if (tmevent)
        delete tmevent;
}

void ImageCanvas::PanToMouse(QPoint mouse_global_pos)
{
    int diffx= mouse_global_pos.x()-mouse_last_global_pos.x();
    int diffy= mouse_global_pos.y()-mouse_last_global_pos.y();

    this->setGeometry(x()+diffx, y()+diffy, width(), height());
    mouse_last_global_pos= mouse_global_pos;
}

void ImageCanvas::MoveFloatLayerToMouse(QPoint mouse_global_pos)
{
    if (rect_selection.size() == QSize(0,0))
        return;

    int diffx= (mouse_global_pos.x()-mouse_last_global_pos.x())/scaling;
    int diffy= (mouse_global_pos.y()-mouse_last_global_pos.y())/scaling;

    if (!diffy && !diffx)
        return;

    SetFloatLayerRect(FloatLayerRect().translated(diffx, diffy));

    mouse_last_global_pos= mouse_global_pos;
}

void ImageCanvas::ResizeFloatLayerToMouse(QPoint mouse_global_pos)
{
    if (rect_selection.size() == QSize(0,0))
        return;

    int diffx= 0, diffy= 0;
    if (transform_mode == TransMode_Horizontal || transform_mode == TransMode_AllAxis || transform_mode == TransMode_KeepAspectRatio)
        diffx= (mouse_global_pos.x()-mouse_last_global_pos.x())/scaling;
    if (transform_mode == TransMode_Vertical || transform_mode == TransMode_AllAxis || transform_mode == TransMode_KeepAspectRatio)
        diffy= (mouse_global_pos.y()-mouse_last_global_pos.y())/scaling;

    QRect new_rect_selection= rect_selection;

    if (!diffy && !diffx)
        return;

    if (transform_mode == TransMode_KeepAspectRatio)
    {
        if (!transform_grabbing_right || !transform_grabbing_bottom)
            return;
        if (floating_layer_old.height() <= 0)
            return;

        new_rect_selection.setRight(new_rect_selection.right()+diffx);
        new_rect_selection.setBottom(new_rect_selection.bottom()+diffy);
        float old_ratio= (float)floating_layer_old.width()/(float)floating_layer_old.height();
        //new_rect_selection.setWidth((float)new_rect_selection.height()*old_ratio);
        new_rect_selection.setHeight((float)new_rect_selection.width()/old_ratio);
    }
    else
    {
        if (transform_grabbing_right)
            new_rect_selection.setRight(new_rect_selection.right()+diffx);
        else
            new_rect_selection.setLeft(new_rect_selection.left()+diffx);
        if (transform_grabbing_bottom)
            new_rect_selection.setBottom(new_rect_selection.bottom()+diffy);
        else
            new_rect_selection.setTop(new_rect_selection.top()+diffy);
    }

    if (new_rect_selection.width() <= 0)
        new_rect_selection.setWidth(1);
    if (new_rect_selection.height() <= 0)
        new_rect_selection.setHeight(1);

    SetFloatLayerRect(new_rect_selection);

    mouse_last_global_pos= mouse_global_pos;
}

void ImageCanvas::UpdateSelectionContentWithImage(QImage content)
{
    // selection.fill(0);

    for (int iy= 0; iy < content.height(); iy++)
    {
        uint8_t* sl_src= content.scanLine(iy);

        for (int ix= 0; ix < content.width(); ix++)
            if (sl_src[ix])
                PlotSelection(rect_selection.x()+ix, rect_selection.y()+iy, true);
    }
}

int ImageCanvas::PenSize(bool primary)
{
    if (primary)
        return current_tool->diameter_a;
    else
        return current_tool->diameter_b;
}

int ImageCanvas::PenColorIndex(bool primary)
{
    if (primary)
        return current_project->PaltableAIndex();
    else
        return current_project->PaltableBIndex();
}