#pragma once

#include "FrameGeometry.h"
#include "LensGuides.h"
#include "LensSimulation.h"

#include <QImage>
#include <QPixmap>
#include <QWidget>

#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

class Document;
class QLabel;
class QPushButton;

// What surrounds the picture (CanvasBackground). Brightness and colour are
// judged against their surround: the same print reads dark against white
// and washed against black. A viewing preference, never in the recipe.
enum class Surround { Dark, MiddleGrey, White };

// The picture, fitted into the window on its surround, with a contact shadow;
// the placeholder before a file is open; the status and any error.
class Canvas : public QWidget
{
    Q_OBJECT
public:
    explicit Canvas(Document &document, QWidget *parent = nullptr);
    void setSurround(Surround surround);
    Surround surround() const { return m_surround; }
    // screen pixels per pixel of the full-size print, as the print is fitted
    // on the canvas; 0 with none
    double fittedZoom() const;

signals:
    void openRequested();

protected:
    void paintEvent(QPaintEvent *) override;
    void resizeEvent(QResizeEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void mouseReleaseEvent(QMouseEvent *) override;
    void contextMenuEvent(QContextMenuEvent *) override;
    void wheelEvent(QWheelEvent *) override;

private:
    QRect pictureRect() const;
    // the original shows in the print's place (Document::showOriginal), alone
    bool originalShowing() const;
    void layoutPlaceholder();
    void layoutCropBar();

    // MARK: the crop, drawn on the whole frame while cropping (CropOverlay)
    enum class Part { None, Corner, Edge, Move, Level };
    struct Hit {
        Part part = Part::None;
        int x = 0, y = 0;           // -1 for the left or top side, 1 for the right or bottom
    };
    PointD frame() const;           // the turned frame, in the preview's pixels
    double scale() const;           // screen pixels per frame pixel
    bool frameShowing() const;      // the frame on screen is the one the crop is drawn on
    QRectF view(const RectD &r) const;
    Hit hit(QPointF at, const QRectF &rect) const;
    void paintCrop(QPainter &p);
    RectD dragged(const Hit &h, const RectD &start, double dx, double dy) const;
    RectD furthest(const RectD &from, const RectD &to) const;
    std::optional<RectD> place(PointD size, double fixed, bool fixedIsX, double near) const;
    // MARK: masks and gradients, drawn and dragged on the print (MaskOverlay)
    QPointF toView(PointD normalised) const;    // a point of the frame on the canvas
    PointD fromView(QPointF v) const;           // and back, kept near the frame
    std::vector<PointD> selectedHandles(std::vector<int> *kinds = nullptr) const;
    void paintMasks(QPainter &p);
    void tintFocusMask(QPainter &p, const FocusMask &mask, const std::vector<QPointF> &pts, const QRect &picture,
                       double reach);
    bool onTurningLine(QPointF at, std::vector<PointD> &origin) const;
    std::string focusMaskAt(QPointF at) const; // the focus mask whose lines or area lie there, or none
    bool lensGuidesVisible() const;
    // the focus shape's unit circle in view pixels; outer: the fall-off's
    // outer boundary's
    QTransform lensTransform(bool outer = false) const;
    void paintLensGuides(QPainter &p);
    // The focus map: what the lens keeps sharp, laid over the picture.
    bool focusMapVisible() const;
    void paintFocusMap(QPainter &p);
    // the map in the frame's own shape, tinted, and what it was made from
    QImage m_focusMap;
    std::vector<double> m_focusMapKey;
    quint64 m_focusMapDepth = 0;
    quint64 m_focusMapMasks = 0;
    // the depth map reduced to the focus map's size, made once a depth map
    std::vector<uint16_t> m_focusPlane;
    quint64 m_focusPlaneDepth = 0;
    QSize m_focusPlaneSize;
    void dragLens(QPointF at, Qt::KeyboardModifiers modifiers);
    lensguides::Part m_lensHandle = lensguides::Part::None;
    LensSimulation m_lensStart;
    QTransform m_lensStartTransform, m_lensStartOuter;
    QPointF m_lensGrab;
    // A dragged dot resizes its shape or, dragged far enough along it, turns
    // it; undecided until the pointer has moved far enough to tell.
    enum class LensDrag { Undecided, Resize, Rotate } m_lensDrag = LensDrag::Undecided;
    double m_lensRotateFrom = 0;    // the pointer's angle around the centre when turning began, radians
    // MARK: the loupe (LoupeView), a round magnifier over the part of the print it shows
    static constexpr double kLoupe = 300;          // its diameter, in the screen's points
    QRectF loupeRect() const;                       // the square around its circle
    bool overLoupe(QPointF at) const;
    void paintLoupe(QPainter &p);
    std::optional<QPointF> m_loupeGrab;             // where in the loupe a drag took hold of it
    int m_loupeWheel = 0;                           // a wheel's turn not yet a whole step (120 to a notch)
    // the preview's print and the loupe's part, scaled down once for a zoom
    // under 1:1 with a filter that averages
    QImage m_loupeShrunk, m_loupePartShrunk;
    qint64 m_loupeShrunkKey = 0, m_loupePartShrunkKey = 0;
    QSize m_loupeShrunkSize, m_loupePartShrunkSize;
    // MARK: the brush of a brush focus mask (Document::brushing)
    bool brushShowing() const;                  // the brush paints where the pointer is
    // whether a focus mask is tinted by its map (its range is worked out) rather than its outline
    static bool rangeShown(const FocusMask &m);
    double brushRadiusInView() const;           // the brush's radius in screen pixels
    void paintBrush(QPainter &p);
    // the selected focus mask's picked range colours: a ring at each place
    void paintRangePicks(QPainter &p);
    // the selected focus mask's picked blur point (FocusMask::fromPoint): a ring with a cross
    void paintBlurPoint(QPainter &p);
    void leaveEvent(QEvent *) override;
    std::vector<FocusMaskPoint> m_brushLine;    // the stroke being drawn, empty when none
    bool m_brushSubtract = false;
    std::optional<QPointF> m_brushAt;           // the pointer, while over the picture
    // the selected brush mask's area, tinted, and what it was made from
    QImage m_brushTint;
    FocusMask m_brushTintMask;     // what it was made for, its amount aside
    int m_brushTintKind = 0;
    qint64 m_brushTintPrint = 0;
    uint m_brushTintColour = 0;
    bool lightUnder(const std::function<bool(QPointF)> &inside) const;
    int m_handle = -1;                          // the handle being dragged, -1 none
    std::vector<PointD> m_handleOrigin;         // the selected item's points as the drag began
    QPointF m_handleStart;

    Hit m_drag;
    std::optional<RectD> m_startRect, m_liveRect;
    QPointF m_dragStart, m_dragNow;
    QWidget *m_cropBar;
    QLabel *m_cropHint;
    QPushButton *m_levelButton;

    Document &m_doc;
    Surround m_surround = Surround::Dark;
    QPushButton *m_open;
    // the picture scaled to its place on screen, made once a frame and size
    QPixmap m_scaled;
    qint64 m_scaledKey = 0;
    QSize m_scaledSize;
    // that frame in grey, under the focus map
    QPixmap m_grey;
    qint64 m_greyKey = 0;
    QSize m_greySize;
};
