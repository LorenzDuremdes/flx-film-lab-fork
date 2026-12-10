#pragma once

#include <QImage>
#include <QPoint>
#include <QPointF>
#include <QRect>

// The print on its way to the screen at 16 bits, rounded to the screen's 8
// once, at the end, with dither.
//
// The renderer used to round the print to 8 bits in its output space; the
// app then converted that for the monitor and scaled it to the window, each
// rounding to 8 bits again. A dark smooth area, a blurred shadow, is only a
// few of those levels deep (four in ProPhoto RGB where sRGB has eight), and
// with the grain averaged away by the scaling it came out in flat patches
// with hard outlines. Now the renderer hands over half float (encode_screen),
// the conversion and the scaling work on 16 bits, and the last step rounds
// with an ordered dither, so the average over any small area stays what the
// print holds.
namespace screenimage {

// The renderer's half-float screen image (RGBA, red first, 8 bytes a pixel)
// as a 16-bit image: opaque, or premultiplied where the print's empty
// corners are transparent.
QImage fromHalf(const uchar *half, qsizetype bytes, int width, int height, bool transparent);

// Whether `image` is one of those, still to be rounded.
bool isDeep(const QImage &image);

// `image` at 8 bits for the screen (RGB32, or ARGB32 premultiplied), each
// level rounded up or down by a blue-noise pattern 64 pixels a side, the
// same for the three colours, so a grey stays grey. `origin` is where its
// first pixel lies on the screen: the pattern stays put when the image
// moves. An 8-bit image is returned as it is.
QImage dithered(const QImage &image, QPoint origin = {});

// The part of a 16-bit `image` under the screen's pixels `device`, magnified
// and rounded the same way: the image's first pixel has its corner at
// `corner`, in the screen's pixels and fractions of them, and each of its
// pixels takes `zoom` of the screen's. Neighbours are blended at 16 bits
// (bilinear, as the painter's smooth transform), and the pattern lies on the
// screen's pixels, so what is rounded is what is seen. Null for an 8-bit image.
QImage magnified(const QImage &image, QPointF corner, double zoom, QRect device);

// The pattern's threshold at a pixel, in [0, 1): floor(value + threshold)
// rounds `value` with the same dither, for the 8-bit exports.
float threshold(int x, int y);

} // namespace screenimage
