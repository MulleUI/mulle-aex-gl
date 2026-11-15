//
// Copyright (c) 2013 Mikko Mononen memon@inside.org
//
// This software is provided 'as-is', without any express or implied
// warranty.  In no event will the authors be held liable for any damages
// arising from the use of this software.
// Permission is granted to anyone to use this software for any purpose,
// including commercial applications, and to alter it and redistribute it
// freely, subject to the following restrictions:
// 1. The origin of this software must not be misrepresented; you must not
//    claim that you wrote the original software. If you use this software
//    in a product, an acknowledgment in the product documentation would be
//    appreciated but is not required.
// 2. Altered source versions must be plainly marked as such, and must not be
//    misrepresented as being the original software.
// 3. This notice may not be removed or altered from any source distribution.
//

#ifndef NANOVG_H
#define NANOVG_H

// DLL export/import for mulle-sde Windows builds
#ifndef MULLE__NANOVG_GLOBAL
# ifdef MULLE__NANOVG_BUILD
#  if defined( _WIN32)
#   define MULLE__NANOVG_GLOBAL    extern __declspec( dllexport)
#  else
#   define MULLE__NANOVG_GLOBAL    extern
#  endif
# else
#  if defined( _WIN32) && !defined( MULLE__NANOVG_INCLUDE_STATIC)
#   define MULLE__NANOVG_GLOBAL    extern __declspec( dllimport)
#  else
#   define MULLE__NANOVG_GLOBAL    extern
#  endif
# endif
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define NVG_PI 3.14159265358979323846264338327f

// Maximum nesting depth of nvgPush / nvgPop. The pushed frames themselves are
// a linked list; this is only a recursion guard.
#define NVG_MAX_FRAMES 16

#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable: 4201)  // nonstandard extension used : nameless struct/union
#endif

typedef struct NVGcontext NVGcontext;

#ifndef NVGcolor_defined__
#define NVGcolor_defined__
struct NVGcolor {
	union {
		float rgba[4];
		struct {
			float r,g,b,a;
		};
	};
};
#endif
typedef struct NVGcolor NVGcolor;

struct NVGpaint {
	float xform[6];
	float extent[2];
	float radius;
	float feather;
	NVGcolor innerColor;
	NVGcolor outerColor;
	int image;
	int clearType;
	int isEmoji;
	int gradientImage;   // 1D LUT texture for multi stop gradients, 0 if unused
};
typedef struct NVGpaint NVGpaint;

enum NVGcontextType {
	NVG_FULL_CONTEXT = 0,
	NVG_PATH_CONTEXT = 1,
	NVG_FONT_CONTEXT = 2
};


enum NVGwinding {
	NVG_CCW = 1,			// Winding for solid shapes
	NVG_CW = 2,				// Winding for holes
};

enum NVGsolidity {
	NVG_SOLID = 1,			// CCW
	NVG_HOLE = 2,			// CW
};

enum NVGlineCap {
	NVG_BUTT,
	NVG_ROUND,
	NVG_SQUARE,
	NVG_BEVEL,
	NVG_MITER,
};

enum NVGalign {
	// Horizontal align
	NVG_ALIGN_LEFT 	= 1<<0,	// Default, align text horizontally to left.
	NVG_ALIGN_CENTER 	= 1<<1,	// Align text horizontally to center.
	NVG_ALIGN_RIGHT 	= 1<<2,	// Align text horizontally to right.
	// Vertical align
	NVG_ALIGN_TOP 		= 1<<3,	// Align text vertically to top.
	NVG_ALIGN_MIDDLE	= 1<<4,	// Align text vertically to middle.
	NVG_ALIGN_BOTTOM	= 1<<5,	// Align text vertically to bottom.
	NVG_ALIGN_BASELINE	= 1<<6, // Default, align text vertically to baseline.
};

enum NVGblendFactor {
	NVG_ZERO = 1<<0,
	NVG_ONE = 1<<1,
	NVG_SRC_COLOR = 1<<2,
	NVG_ONE_MINUS_SRC_COLOR = 1<<3,
	NVG_DST_COLOR = 1<<4,
	NVG_ONE_MINUS_DST_COLOR = 1<<5,
	NVG_SRC_ALPHA = 1<<6,
	NVG_ONE_MINUS_SRC_ALPHA = 1<<7,
	NVG_DST_ALPHA = 1<<8,
	NVG_ONE_MINUS_DST_ALPHA = 1<<9,
	NVG_SRC_ALPHA_SATURATE = 1<<10,
};

enum NVGcompositeOperation {
	NVG_SOURCE_OVER,
	NVG_SOURCE_IN,
	NVG_SOURCE_OUT,
	NVG_ATOP,
	NVG_DESTINATION_OVER,
	NVG_DESTINATION_IN,
	NVG_DESTINATION_OUT,
	NVG_DESTINATION_ATOP,
	NVG_LIGHTER,
	NVG_COPY,
	NVG_XOR,
};

struct NVGcompositeOperationState {
	int srcRGB;
	int dstRGB;
	int srcAlpha;
	int dstAlpha;
};
typedef struct NVGcompositeOperationState NVGcompositeOperationState;

struct NVGglyphPosition {
	const char* str;	// Position of the glyph in the input string.
	float x;			// The x-coordinate of the logical glyph position.
	float minx, maxx;	// The bounds of the glyph shape.
	float miny, maxy; // The bounds of the glyph shape.
};
typedef struct NVGglyphPosition NVGglyphPosition;

struct NVGtextRow {
	const char* start;	// Pointer to the input text where the row starts.
	const char* end;	// Pointer to the input text where the row ends (one past the last character).
	const char* next;	// Pointer to the beginning of the next row.
	float width;		// Logical width of the row.
	float minx, maxx;	// Actual bounds of the row. Logical with and bounds can differ because of kerning and some parts over extending.
};
typedef struct NVGtextRow NVGtextRow;

enum NVGimageFlags {
	NVG_IMAGE_GENERATE_MIPMAPS	= 1<<0,     // Generate mipmaps during creation of the image.
	NVG_IMAGE_REPEATX			= 1<<1,		// Repeat image in X direction.
	NVG_IMAGE_REPEATY			= 1<<2,		// Repeat image in Y direction.
	NVG_IMAGE_FLIPY				= 1<<3,		// Flips (inverses) image in Y direction when rendered.
	NVG_IMAGE_PREMULTIPLIED		= 1<<4,		// Image data has premultiplied alpha.
	NVG_IMAGE_NEAREST			= 1<<5,		// Image interpolation is Nearest instead Linear
	NVG_IMAGE_MSAA          = 1<<6,     // only usable with nvgluCreateFramebuffer
	NVG_IMAGE_RBO_LESS      = 1<<7,     // convenience for framebuffer creation (no stencil RBO)
	NVG_IMAGE_STENCIL_LESS  = NVG_IMAGE_RBO_LESS,
	NVG_IMAGE_RENDER_TARGET = 1<<8,     // Image can be used as render target (Vulkan: adds COLOR_ATTACHMENT usage)
	NVG_IMAGE_DEPTH         = 1<<9      // nvgluCreateFramebuffer: attach a depth renderbuffer
	// NVG_IMAGE_NODELETE 1 <<16 (defined elsewhere)
};

enum NVGtess {
	NVG_TESS_SUBDIVISION,  // De Casteljau subdivision. Default.
	NVG_TESS_AFD           // Adaptive forward differencing. Try this algorithm for better tessellation performance.
};

// Begin drawing a new frame
// Calls to nanovg drawing API should be wrapped in nvgBeginFrame() & nvgEndFrame()
// nvgBeginFrame() defines the size of the window to render to in relation currently
// set viewport (i.e. glViewport on GL backends). Device pixel ration allows to
// control the rendering on Hi-DPI devices.
// For example, GLFW returns two dimension for an opened window: window size and
// frame buffer size. In that case you would set windowWidth/Height to the window size
// devicePixelRatio to: frameBufferWidth / windowWidth.
MULLE__NANOVG_GLOBAL
void nvgBeginFrame(NVGcontext* ctx, float windowWidth, float windowHeight, float devicePixelRatio);

// Cancels drawing the current frame.
MULLE__NANOVG_GLOBAL
void nvgCancelFrame(NVGcontext* ctx);

// Flushes drawing, then resets current state, changes view port.
// must be preceeded by a nvgBeginFrame and followed by a nvgEndFrame
MULLE__NANOVG_GLOBAL
void nvgChangeFrame(NVGcontext* ctx, float windowWidth, float windowHeight, float devicePixelRatio);

// Just flushes drawing does nothing else. Like nvgEndFrame but does not
// throw away font texture cache
MULLE__NANOVG_GLOBAL
void nvgFlushFrame(NVGcontext* ctx);

// Ends drawing flushing remaining render state.
MULLE__NANOVG_GLOBAL
void nvgEndFrame(NVGcontext* ctx);

// Saves the current frame and starts a clean one for another render target.
// The frame keeps the state stack, the viewport, the device pixel ratio, the
// draw counters and the current path. Nestable up to NVG_MAX_FRAMES levels.
// Requires an active frame (nvgBeginFrame) and must be paired with nvgPop.
// Aborts in all builds on misuse: no active frame, wrong context type, too
// deep, or an allocation failure.
MULLE__NANOVG_GLOBAL
void nvgPush(NVGcontext* ctx, float windowWidth, float windowHeight, float devicePixelRatio);

// Ends the current frame and reinstates the frame saved by nvgPush.
// Does not flush and does not prune the font atlas, the outer nvgEndFrame does.
MULLE__NANOVG_GLOBAL
void nvgPop(NVGcontext* ctx);

//
// Composite operation
//
// The composite operations in NanoVG are modeled after HTML Canvas API, and
// the blend func is based on OpenGL (see corresponding manuals for more info).
// The colors in the blending state have premultiplied alpha.

// Sets the composite operation. The op parameter should be one of NVGcompositeOperation.
MULLE__NANOVG_GLOBAL
void nvgGlobalCompositeOperation(NVGcontext* ctx, int op);

// Sets the composite operation with custom pixel arithmetic. The parameters should be one of NVGblendFactor.
MULLE__NANOVG_GLOBAL
void nvgGlobalCompositeBlendFunc(NVGcontext* ctx, int sfactor, int dfactor);

// Sets the composite operation with custom pixel arithmetic for RGB and alpha components separately. The parameters should be one of NVGblendFactor.
MULLE__NANOVG_GLOBAL
void nvgGlobalCompositeBlendFuncSeparate(NVGcontext* ctx, int srcRGB, int dstRGB, int srcAlpha, int dstAlpha);

//
// Color utils
//
// Colors in NanoVG are stored as unsigned ints in ABGR format.

// Returns a color value from red, green, blue values. Alpha will be set to 255 (1.0f).
MULLE__NANOVG_GLOBAL
NVGcolor nvgRGB(unsigned char r, unsigned char g, unsigned char b);

// Returns a color value from red, green, blue values. Alpha will be set to 1.0f.
MULLE__NANOVG_GLOBAL
NVGcolor nvgRGBf(float r, float g, float b);


// Returns a color value from red, green, blue and alpha values.
MULLE__NANOVG_GLOBAL
NVGcolor nvgRGBA(unsigned char r, unsigned char g, unsigned char b, unsigned char a);

// Returns a color value from red, green, blue and alpha values.
MULLE__NANOVG_GLOBAL
NVGcolor nvgRGBAf(float r, float g, float b, float a);


// Linearly interpolates from color c0 to c1, and returns resulting color value.
MULLE__NANOVG_GLOBAL
NVGcolor nvgLerpRGBA(NVGcolor c0, NVGcolor c1, float u);

// Sets transparency of a color value.
MULLE__NANOVG_GLOBAL
NVGcolor nvgTransRGBA(NVGcolor c0, unsigned char a);

// Sets transparency of a color value.
MULLE__NANOVG_GLOBAL
NVGcolor nvgTransRGBAf(NVGcolor c0, float a);

// Returns color value specified by hue, saturation and lightness.
// HSL values are all in range [0..1], alpha will be set to 255.
MULLE__NANOVG_GLOBAL
NVGcolor nvgHSL(float h, float s, float l);

// Returns color value specified by hue, saturation and lightness and alpha.
// HSL values are all in range [0..1], alpha in range [0..255]
MULLE__NANOVG_GLOBAL
NVGcolor nvgHSLA(float h, float s, float l, unsigned char a);

//
// State Handling
//
// NanoVG contains state which represents how paths will be rendered.
// The state contains transform, fill and stroke styles, text and font styles,
// and scissor clipping.

// Pushes and saves the current render state into a state stack.
// A matching nvgRestore() must be used to restore the state.
MULLE__NANOVG_GLOBAL
void nvgSave(NVGcontext* ctx);

// Pops and restores current render state.
MULLE__NANOVG_GLOBAL
void nvgRestore(NVGcontext* ctx);

// Resets current render state to default values. Does not affect the render state stack.
MULLE__NANOVG_GLOBAL
void nvgReset(NVGcontext* ctx);

//
// Render styles
//
// Fill and stroke render style can be either a solid color or a paint which is a gradient or a pattern.
// Solid color is simply defined as a color value, different kinds of paints can be created
// using nvgLinearGradient(), nvgBoxGradient(), nvgRadialGradient() and nvgImagePattern().
//
// Current render style can be saved and restored using nvgSave() and nvgRestore().

// Sets whether to draw antialias for nvgStroke() and nvgFill(). It's enabled by default.
MULLE__NANOVG_GLOBAL
void nvgShapeAntiAlias(NVGcontext* ctx, int enabled);

// Sets current stroke style to a solid color.
MULLE__NANOVG_GLOBAL
void nvgStrokeColor(NVGcontext* ctx, NVGcolor color);

// Sets current stroke style to a paint, which can be a one of the gradients or a pattern.
MULLE__NANOVG_GLOBAL
void nvgStrokePaint(NVGcontext* ctx, NVGpaint paint);

// Sets current fill style to a solid color.
MULLE__NANOVG_GLOBAL
void nvgFillColor(NVGcontext* ctx, NVGcolor color);

// @mulle-nanovg@ >
// Sets whether to use cleartype, default disabled
MULLE__NANOVG_GLOBAL
void nvgClearType(NVGcontext* ctx, int enabled);

// this is the same as nvgFillColor, but use it for text fills, this
// resets the nvgTextBackgroundColor to white or black depending on the
// sum of the color values
MULLE__NANOVG_GLOBAL
void nvgTextColor( NVGcontext* ctx, NVGcolor color);

// use this to support cleartype and provide the proper background color
// (hint: cleartype only looks good for known monochromatic backgrounds)
// must be set after nvgTextColor
MULLE__NANOVG_GLOBAL
void nvgTextBackgroundColor( NVGcontext* ctx, NVGcolor color);
// @mulle-nanovg@ <

// Sets current fill style to a paint, which can be a one of the gradients or a pattern.
MULLE__NANOVG_GLOBAL
void nvgFillPaint(NVGcontext* ctx, NVGpaint paint);

// Sets the miter limit of the stroke style.
// Miter limit controls when a sharp corner is beveled.
MULLE__NANOVG_GLOBAL
void nvgMiterLimit(NVGcontext* ctx, float limit);

// Sets the stroke width of the stroke style.
MULLE__NANOVG_GLOBAL
void nvgStrokeWidth(NVGcontext* ctx, float size);

// Sets how the end of the line (cap) is drawn,
// Can be one of: NVG_BUTT (default), NVG_ROUND, NVG_SQUARE.
MULLE__NANOVG_GLOBAL
void nvgLineCap(NVGcontext* ctx, int cap);

// Sets how sharp path corners are drawn.
// Can be one of NVG_MITER (default), NVG_ROUND, NVG_BEVEL.
MULLE__NANOVG_GLOBAL
void nvgLineJoin(NVGcontext* ctx, int join);

// Sets the transparency applied to all rendered shapes.
// Already transparent paths will get proportionally more transparent as well.
MULLE__NANOVG_GLOBAL
void nvgGlobalAlpha(NVGcontext* ctx, float alpha);

// Sets the bezier tessellation algorithm.
// Can be one of: NVG_TESS_SUBDIVISION (default), NVG_TESS_AFD.
MULLE__NANOVG_GLOBAL
void nvgBezierTessellation(NVGcontext* ctx, int tess);

//
// Transforms
//
// The paths, gradients, patterns and scissor region are transformed by an transformation
// matrix at the time when they are passed to the API.
// The current transformation matrix is a affine matrix:
//   [sx kx tx]
//   [ky sy ty]
//   [ 0  0  1]
// Where: sx,sy define scaling, kx,ky skewing, and tx,ty translation.
// The last row is assumed to be 0,0,1 and is not stored.
//
// Apart from nvgResetTransform(), each transformation function first creates
// specific transformation matrix and pre-multiplies the current transformation by it.
//
// Current coordinate system (transformation) can be saved and restored using nvgSave() and nvgRestore().

// Resets current transform to a identity matrix.
MULLE__NANOVG_GLOBAL
void nvgResetTransform(NVGcontext* ctx);

// Premultiplies current coordinate system by specified matrix.
// The parameters are interpreted as matrix as follows:
//   [a c e]
//   [b d f]
//   [0 0 1]
MULLE__NANOVG_GLOBAL
void nvgTransform(NVGcontext* ctx, float a, float b, float c, float d, float e, float f);

// Translates current coordinate system.
MULLE__NANOVG_GLOBAL
void nvgTranslate(NVGcontext* ctx, float x, float y);

// Rotates current coordinate system. Angle is specified in radians.
MULLE__NANOVG_GLOBAL
void nvgRotate(NVGcontext* ctx, float angle);

// Skews the current coordinate system along X axis. Angle is specified in radians.
MULLE__NANOVG_GLOBAL
void nvgSkewX(NVGcontext* ctx, float angle);

// Skews the current coordinate system along Y axis. Angle is specified in radians.
MULLE__NANOVG_GLOBAL
void nvgSkewY(NVGcontext* ctx, float angle);

// Scales the current coordinate system.
MULLE__NANOVG_GLOBAL
void nvgScale(NVGcontext* ctx, float x, float y);

// Stores the top part (a-f) of the current transformation matrix in to the specified buffer.
//   [a c e]
//   [b d f]
//   [0 0 1]
// There should be space for 6 floats in the return buffer for the values a-f.
MULLE__NANOVG_GLOBAL
void nvgCurrentTransform(NVGcontext* ctx, float* xform);


// The following functions can be used to make calculations on 2x3 transformation matrices.
// A 2x3 matrix is represented as float[6].

// Sets the transform to identity matrix.
MULLE__NANOVG_GLOBAL
void nvgTransformIdentity(float* dst);

// Sets the transform to translation matrix matrix.
MULLE__NANOVG_GLOBAL
void nvgTransformTranslate(float* dst, float tx, float ty);

// Sets the transform to scale matrix.
MULLE__NANOVG_GLOBAL
void nvgTransformScale(float* dst, float sx, float sy);

// Sets the transform to rotate matrix. Angle is specified in radians.
MULLE__NANOVG_GLOBAL
void nvgTransformRotate(float* dst, float a);

// Sets the transform to skew-x matrix. Angle is specified in radians.
MULLE__NANOVG_GLOBAL
void nvgTransformSkewX(float* dst, float a);

// Sets the transform to skew-y matrix. Angle is specified in radians.
MULLE__NANOVG_GLOBAL
void nvgTransformSkewY(float* dst, float a);

// Sets the transform to the result of multiplication of two transforms, of A = A*B.
MULLE__NANOVG_GLOBAL
void nvgTransformMultiply(float* dst, const float* src);

// Sets the transform to the result of multiplication of two transforms, of A = B*A.
MULLE__NANOVG_GLOBAL
void nvgTransformPremultiply(float* dst, const float* src);

// Sets the destination to inverse of specified transform.
// Returns 1 if the inverse could be calculated, else 0.
MULLE__NANOVG_GLOBAL
int nvgTransformInverse(float* dst, const float* src);

// Transform a point by given transform.
MULLE__NANOVG_GLOBAL
void nvgTransformPoint(float* dstx, float* dsty, const float* xform, float srcx, float srcy);

// Converts degrees to radians and vice versa.
MULLE__NANOVG_GLOBAL
float nvgDegToRad(float deg);
MULLE__NANOVG_GLOBAL
float nvgRadToDeg(float rad);

//
// Images
//
// NanoVG allows you to load jpg, png, psd, tga, pic and gif files to be used for rendering.
// In addition you can upload your own image. The image loading is provided by stb_image.
// The parameter imageFlags is combination of flags defined in NVGimageFlags.

// Creates image by loading it from the disk from specified file name.
// Returns handle to the image.
MULLE__NANOVG_GLOBAL
int nvgCreateImage(NVGcontext* ctx, const char* filename, int imageFlags);

// Creates image by loading it from the specified chunk of memory.
// Returns handle to the image.
MULLE__NANOVG_GLOBAL
int nvgCreateImageMem(NVGcontext* ctx, int imageFlags, unsigned char* data, int ndata);

// Creates image from specified image data.
// Returns handle to the image.
MULLE__NANOVG_GLOBAL
int nvgCreateImageRGBA(NVGcontext* ctx, int w, int h, int imageFlags, const unsigned char* data);

// Updates image data specified by image handle.
MULLE__NANOVG_GLOBAL
void nvgUpdateImage(NVGcontext* ctx, int image, const unsigned char* data);

// Returns the dimensions of a created image.
MULLE__NANOVG_GLOBAL
void nvgImageSize(NVGcontext* ctx, int image, int* w, int* h);

// Deletes created image.
MULLE__NANOVG_GLOBAL
void nvgDeleteImage(NVGcontext* ctx, int image);

// @mulle-nanovg@ >
// This is like nvglCreateImageFromHandleGL3
// shareID as the dst context. In order to share images, the windows these
// contexts belong to, must have been created with object sharing.
// Returns handle to the image.
MULLE__NANOVG_GLOBAL
int nvgCreateImageTexture(NVGcontext* ctx, int w, int h, int imageFlags, int type, void **texture);

// Get the OpenGL/Vulkan texture opaque handle (OpenGL is really unsigned int)
MULLE__NANOVG_GLOBAL
void nvgImageTextureInfo( NVGcontext* ctx, int image, int *imageFlags, int *type, void **texture);

// Relinquish OpenGL/Vulkan texture id, so it won't be delete when the
// image is deleted
MULLE__NANOVG_GLOBAL
void nvgForgetImageTexture(NVGcontext* ctx, int image);
// @mulle-nanovg@ <

//
// Paints
//
// NanoVG supports four types of paints: linear gradient, box gradient, radial gradient and image pattern.
// These can be used as paints for strokes and fills.

// Creates and returns a linear gradient. Parameters (sx,sy)-(ex,ey) specify the start and end coordinates
// of the linear gradient, icol specifies the start color and ocol the end color.
// The gradient is transformed by the current transform when it is passed to nvgFillPaint() or nvgStrokePaint().
MULLE__NANOVG_GLOBAL
NVGpaint nvgLinearGradient(NVGcontext* ctx, float sx, float sy, float ex, float ey,
							NVGcolor icol, NVGcolor ocol);

// Creates and returns a box gradient. Box gradient is a feathered rounded rectangle, it is useful for rendering
// drop shadows or highlights for boxes. Parameters (x,y) define the top-left corner of the rectangle,
// (w,h) define the size of the rectangle, r defines the corner radius, and f feather. Feather defines how blurry
// the border of the rectangle is. Parameter icol specifies the inner color and ocol the outer color of the gradient.
// The gradient is transformed by the current transform when it is passed to nvgFillPaint() or nvgStrokePaint().
MULLE__NANOVG_GLOBAL
NVGpaint nvgBoxGradient(NVGcontext* ctx, float x, float y, float w, float h,
						float r, float f, NVGcolor icol, NVGcolor ocol);

// Creates and returns a radial gradient. Parameters (cx,cy) specify the center, inr and outr specify
// the inner and outer radius of the gradient, icol specifies the start color and ocol the end color.
// The gradient is transformed by the current transform when it is passed to nvgFillPaint() or nvgStrokePaint().
MULLE__NANOVG_GLOBAL
NVGpaint nvgRadialGradient(NVGcontext* ctx, float cx, float cy, float inr, float outr,
							NVGcolor icol, NVGcolor ocol);

// Creates and returns an image pattern. Parameters (ox,oy) specify the left-top location of the image pattern,
// (ex,ey) the size of one image, angle rotation around the top-left corner, image is handle to the image to render.
// The gradient is transformed by the current transform when it is passed to nvgFillPaint() or nvgStrokePaint().
MULLE__NANOVG_GLOBAL
NVGpaint nvgImagePattern(NVGcontext* ctx, float ox, float oy, float ex, float ey,
						 float angle, int image, float alpha);

// Creates a gradient lookup table image for multi stop gradients. colors and
// stops must have nstops entries, stops must be sorted ascending and cover the
// range 0.0 to 1.0. The LUT is a width x 1 premultiplied image, which is
// sampled with linear filtering and clamped at the ends.
// Returns an image handle, which is deleted with nvgDeleteImage().
MULLE__NANOVG_GLOBAL
int nvgCreateGradientLUT(NVGcontext* ctx, const NVGcolor* colors, const float* stops,
						 int nstops, int width);

// Creates and returns a linear gradient with any number of color stops, taken
// from a LUT image created by nvgCreateGradientLUT(). Parameters (sx,sy)-(ex,ey)
// specify the start and end coordinates like nvgLinearGradient does.
// The gradient is transformed by the current transform when it is passed to
// nvgFillPaint() or nvgStrokePaint().
MULLE__NANOVG_GLOBAL
NVGpaint nvgLinearGradientLUT(NVGcontext* ctx, float sx, float sy, float ex, float ey,
							  int lutImage);

//
// Scissoring
//
// Scissoring allows you to clip the rendering into a rectangle. This is useful for various
// user interface cases like rendering a text edit or a timeline.

// Sets the current scissor rectangle.
// The scissor rectangle is transformed by the current transform.
MULLE__NANOVG_GLOBAL
void nvgScissor(NVGcontext* ctx, float x, float y, float w, float h);

// Intersects current scissor rectangle with the specified rectangle.
// The scissor rectangle is transformed by the current transform.
// Note: in case the rotation of previous scissor rect differs from
// the current one, the intersection will be done between the specified
// rectangle and the previous scissor rectangle transformed in the current
// transform space. The resulting shape is always rectangle.
MULLE__NANOVG_GLOBAL
void nvgIntersectScissor(NVGcontext* ctx, float x, float y, float w, float h);

// Reset and disables scissoring.
MULLE__NANOVG_GLOBAL
void nvgResetScissor(NVGcontext* ctx);

//
// Path clipping
//
// Clips subsequent drawing to the current path. The path is filled without
// anti aliasing into a mask texture, so the clip can be any shape. The mask
// lives until the end of the frame, nvgSave and nvgRestore restore it.
void nvgClipPath(NVGcontext* ctx);
void nvgResetClipPath(NVGcontext* ctx);

//
// Paths
//
// Drawing a new shape starts with nvgBeginPath(), it clears all the currently defined paths.
// Then you define one or more paths and sub-paths which describe the shape. The are functions
// to draw common shapes like rectangles and circles, and lower level step-by-step functions,
// which allow to define a path curve by curve.
//
// NanoVG uses even-odd fill rule to draw the shapes. Solid shapes should have counter clockwise
// winding and holes should have counter clockwise order. To specify winding of a path you can
// call nvgPathWinding(). This is useful especially for the common shapes, which are drawn CCW.
//
// Finally you can fill the path using current fill style by calling nvgFill(), and stroke it
// with current stroke style by calling nvgStroke().
//
// The curve segments and sub-paths are transformed by the current transform.

// Clears the current path and sub-paths.
MULLE__NANOVG_GLOBAL
void nvgBeginPath(NVGcontext* ctx);

// Starts new sub-path with specified point as first point.
MULLE__NANOVG_GLOBAL
void nvgMoveTo(NVGcontext* ctx, float x, float y);

// Adds line segment from the last point in the path to the specified point.
MULLE__NANOVG_GLOBAL
void nvgLineTo(NVGcontext* ctx, float x, float y);

// Adds cubic bezier segment from last point in the path via two control points to the specified point.
MULLE__NANOVG_GLOBAL
void nvgBezierTo(NVGcontext* ctx, float c1x, float c1y, float c2x, float c2y, float x, float y);

// Adds quadratic bezier segment from last point in the path via a control point to the specified point.
MULLE__NANOVG_GLOBAL
void nvgQuadTo(NVGcontext* ctx, float cx, float cy, float x, float y);

// Adds an arc segment at the corner defined by the last path point, and two specified points.
MULLE__NANOVG_GLOBAL
void nvgArcTo(NVGcontext* ctx, float x1, float y1, float x2, float y2, float radius);

// Closes current sub-path with a line segment.
MULLE__NANOVG_GLOBAL
void nvgClosePath(NVGcontext* ctx);

// Sets the current sub-path winding, see NVGwinding and NVGsolidity.
MULLE__NANOVG_GLOBAL
void nvgPathWinding(NVGcontext* ctx, int dir);

// Creates new circle arc shaped sub-path. The arc center is at cx,cy, the arc radius is r,
// and the arc is drawn from angle a0 to a1, and swept in direction dir (NVG_CCW, or NVG_CW).
// Angles are specified in radians.
MULLE__NANOVG_GLOBAL
void nvgArc(NVGcontext* ctx, float cx, float cy, float r, float a0, float a1, int dir);

// Creates new rectangle shaped sub-path.
MULLE__NANOVG_GLOBAL
void nvgRect(NVGcontext* ctx, float x, float y, float w, float h);

// Creates new rounded rectangle shaped sub-path.
MULLE__NANOVG_GLOBAL
void nvgRoundedRect(NVGcontext* ctx, float x, float y, float w, float h, float r);

// Creates new rounded rectangle shaped sub-path with varying radii for each corner.
MULLE__NANOVG_GLOBAL
void nvgRoundedRectVarying(NVGcontext* ctx, float x, float y, float w, float h, float radTopLeft, float radTopRight, float radBottomRight, float radBottomLeft);

// Creates new ellipse shaped sub-path.
MULLE__NANOVG_GLOBAL
void nvgEllipse(NVGcontext* ctx, float cx, float cy, float rx, float ry);

// Creates new circle shaped sub-path.
MULLE__NANOVG_GLOBAL
void nvgCircle(NVGcontext* ctx, float cx, float cy, float r);

// Fills the current path with current fill style.
MULLE__NANOVG_GLOBAL
void nvgFill(NVGcontext* ctx);

// Fills the current path with current stroke style.
MULLE__NANOVG_GLOBAL
void nvgStroke(NVGcontext* ctx);

// Call this on a NVG_PATH_ONLY context to create tesselation info. This is
// only useful to execute on "path" before calling nvgCopyPath (see below).
// If there is lots of tesselation generated pre-computing this can be a win
MULLE__NANOVG_GLOBAL
void  nvgPrecompilePath(NVGcontext *ctx);

// Reuse an existing path contained in another context, which is most likely
// a NVG_PATH_ONLY context (but does not have to be). If path is NULL or same
// as ctx, this is the same as calling nvgBeginPath
MULLE__NANOVG_GLOBAL
void nvgCopyPath(NVGcontext* ctx, NVGcontext *path);

//
// Text
//
// NanoVG allows you to load .ttf files and use the font to render text.
//
// The appearance of the text can be defined by setting the current text style
// and by specifying the fill color. Common text and font settings such as
// font size, letter spacing and text align are supported. Font blur allows you
// to create simple text effects such as drop shadows.
//
// At render time the font face can be set based on the font handles or name.
//
// Font measure functions return values in local space, the calculations are
// carried in the same resolution as the final rendering. This is done because
// the text glyph positions are snapped to the nearest pixels sharp rendering.
//
// The local space means that values are not rotated or scale as per the current
// transformation. For example if you set font size to 12, which would mean that
// line height is 16, then regardless of the current scaling and rotation, the
// returned line height is always 16. Some measures may vary because of the scaling
// since aforementioned pixel snapping.
//
// While this may sound a little odd, the setup allows you to always render the
// same way regardless of scaling. I.e. following works regardless of scaling:
//
//		const char* txt = "Text me up.";
//		nvgTextBounds(vg, x,y, txt, NULL, bounds);
//		nvgBeginPath(vg);
//		nvgRect(vg, bounds[0],bounds[1], bounds[2]-bounds[0], bounds[3]-bounds[1]);
//		nvgFill(vg);
//
// Note: currently only solid color fill is supported for text.

// Creates font by loading it from the disk from specified file name.
// Returns handle to the font.
MULLE__NANOVG_GLOBAL
int nvgCreateFont(NVGcontext* ctx, const char* name, const char* filename);

// fontIndex specifies which font face to load from a .ttf/.ttc file.
MULLE__NANOVG_GLOBAL
int nvgCreateFontAtIndex(NVGcontext* ctx, const char* name, const char* filename, const int fontIndex);

// Creates font by loading it from the specified memory chunk.
// Returns handle to the font.
MULLE__NANOVG_GLOBAL
int nvgCreateFontMem(NVGcontext* ctx, const char* name, unsigned char* data, int ndata, int freeData);

// fontIndex specifies which font face to load from a .ttf/.ttc file.
MULLE__NANOVG_GLOBAL
int nvgCreateFontMemAtIndex(NVGcontext* ctx, const char* name, unsigned char* data, int ndata, int freeData, const int fontIndex);

// Finds a loaded font of specified name, and returns handle to it, or -1 if the font is not found.
MULLE__NANOVG_GLOBAL
int nvgFindFont(NVGcontext* ctx, const char* name);

// Adds a fallback font by handle.
MULLE__NANOVG_GLOBAL
int nvgAddFallbackFontId(NVGcontext* ctx, int baseFont, int fallbackFont);

// Adds a fallback font by name.
MULLE__NANOVG_GLOBAL
int nvgAddFallbackFont(NVGcontext* ctx, const char* baseFont, const char* fallbackFont);

// Resets fallback fonts by handle.
MULLE__NANOVG_GLOBAL
void nvgResetFallbackFontsId(NVGcontext* ctx, int baseFont);

// Resets fallback fonts by name.
MULLE__NANOVG_GLOBAL
void nvgResetFallbackFonts(NVGcontext* ctx, const char* baseFont);

// Sets the emoji font by id. Emoji glyphs are rendered in color.
MULLE__NANOVG_GLOBAL
int nvgSetEmojiFontId(NVGcontext* ctx, int fontId);

// Sets the emoji font by name.
MULLE__NANOVG_GLOBAL
int nvgSetEmojiFont(NVGcontext* ctx, const char* name);

// Sets the font size of current text style.
MULLE__NANOVG_GLOBAL
void nvgFontSize(NVGcontext* ctx, float size);

// Sets the blur of current text style.
MULLE__NANOVG_GLOBAL
void nvgFontBlur(NVGcontext* ctx, float blur);

// Sets the letter spacing of current text style.
MULLE__NANOVG_GLOBAL
void nvgTextLetterSpacing(NVGcontext* ctx, float spacing);

// Sets the proportional line height of current text style. The line height is specified as multiple of font size.
MULLE__NANOVG_GLOBAL
void nvgTextLineHeight(NVGcontext* ctx, float lineHeight);

// Sets the text align of current text style, see NVGalign for options.
MULLE__NANOVG_GLOBAL
void nvgTextAlign(NVGcontext* ctx, int align);

// Sets the font face based on specified id of current text style.
MULLE__NANOVG_GLOBAL
void nvgFontFaceId(NVGcontext* ctx, int font);

// Sets the font face based on specified name of current text style.
MULLE__NANOVG_GLOBAL
void nvgFontFace(NVGcontext* ctx, const char* font);

// Draws text string at specified location. If end is specified only the sub-string up to the end is drawn.
MULLE__NANOVG_GLOBAL
float nvgText(NVGcontext* ctx, float x, float y, const char* string, const char* end);

// Draws multi-line text string at specified location wrapped at the specified width. If end is specified only the sub-string up to the end is drawn.
// White space is stripped at the beginning of the rows, the text is split at word boundaries or when new-line characters are encountered.
// Words longer than the max width are slit at nearest character (i.e. no hyphenation).
MULLE__NANOVG_GLOBAL
void nvgTextBox(NVGcontext* ctx, float x, float y, float breakRowWidth, const char* string, const char* end);

// Measures the specified text string. Parameter bounds should be a pointer to float[4],
// if the bounding box of the text should be returned. The bounds value are [xmin,ymin, xmax,ymax]
// Returns the horizontal advance of the measured text (i.e. where the next character should drawn).
// Measured values are returned in local coordinate space.
MULLE__NANOVG_GLOBAL
float nvgTextBounds(NVGcontext* ctx, float x, float y, const char* string, const char* end, float* bounds);

// @mulle-nanovg@ >>
// Measures the specified text string. The returned bounds values are [xmin,ymin, xmax,ymax, ytop, ybot].
// xmin,ymin - xmax,ymax denote the area where actually pixels are drawn. ytop/ybot are the values
// you'd get from nvgTextBounds bounds[1] and bounds[3]. They are the top and the bottom of the text line.
// They are all zero, if there was some error, or there is nothing to display.
// Measured values are returned in local coordinate space.
MULLE__NANOVG_GLOBAL
void nvgTextVisualBounds(NVGcontext* ctx, float x, float y, const char* string, const char* end, float bounds[ 6]);
// @mulle-nanovg@ <<

// Measures the specified multi-text string. Parameter bounds should be a pointer to float[4],
// if the bounding box of the text should be returned. The bounds value are [xmin,ymin, xmax,ymax]
// Measured values are returned in local coordinate space.
MULLE__NANOVG_GLOBAL
void nvgTextBoxBounds(NVGcontext* ctx, float x, float y, float breakRowWidth, const char* string, const char* end, float* bounds);

// Calculates the glyph x positions of the specified text. If end is specified only the sub-string will be used.
// Measured values are returned in local coordinate space.
MULLE__NANOVG_GLOBAL
int nvgTextGlyphPositions(NVGcontext* ctx, float x, float y, const char* string, const char* end, NVGglyphPosition* positions, int maxPositions);

// Returns the vertical metrics based on the current text style.
// Measured values are returned in local coordinate space.
MULLE__NANOVG_GLOBAL
void nvgTextMetrics(NVGcontext* ctx, float* ascender, float* descender, float* lineh);

MULLE__NANOVG_GLOBAL
void nvgTextMetricsWithGap(NVGcontext* ctx, float* ascender, float* descender, float* lineh, float* lineGap);


// @mulle-nanovg@ >>
// Returns the vertical metrics based on the current text style. These metrics
// are measured on the actual bitmap font used by the nanovg font atlas.
// Measured values are returned in local coordinate space.
MULLE__NANOVG_GLOBAL
void nvgTextVisualMetrics(NVGcontext* ctx, float* ascender, float* descender, float* lineh);

// Attributed text: render a string with per-run color/font/size changes.
// Attributes tile the string contiguously: run 0 starts at `string` and ends
// at attributes[0].end; run i starts at attributes[i-1].end.
// The last attribute's end must equal `end` (or end-of-string if end==NULL).
struct NVGtextAttribute
{
   const char   *end;             // pointer past last byte of this run
   NVGcolor      textColor;       // innerColor for this run
   NVGcolor      backgroundColor; // outerColor (ClearType hint) for this run
   int           fontId;          // -1 = inherit from current nvg state
   float         fontSize;        // <=0 = inherit from current nvg state
   float         yOffset;         //  0 = baseline, negative = up (superscript)
};
typedef struct NVGtextAttribute NVGtextAttribute;

// Renders attributed text. Returns x advance (like nvgText).
MULLE__NANOVG_GLOBAL
float nvgAttributedText(NVGcontext* ctx, float x, float y,
                        const char* string, const char* end,
                        struct NVGtextAttribute* attributes, int nAttributes);
// @mulle-nanovg@ <<

// Breaks the specified text into lines. If end is specified only the sub-string will be used.
// White space is stripped at the beginning of the rows, the text is split at word boundaries or when new-line characters are encountered.
// Words longer than the max width are slit at nearest character (i.e. no hyphenation).
MULLE__NANOVG_GLOBAL
int nvgTextBreakLines(NVGcontext* ctx, const char* string, const char* end, float breakRowWidth, NVGtextRow* rows, int maxRows);

// Get the FT_Face as a void * or stbtt_fontinfo * for the a font. If the font
// is -1, the current font is used. This function can be useful, if you want to
// do more intricate font handling. If NULL is returned you haven't set up the
// font yet. Once you get the font handle, changes in font state like
// nvgFontSize, nvgTextAlign and so forth will not affect the font (!), until
// you call nvgGetFontHandle or any other font querying function like
// nvgTextMetrics or nvgText.
MULLE__NANOVG_GLOBAL
void *nvgGetFontHandle(NVGcontext* ctx, int font);

// TODO: move elsewhere ?
#ifdef NVG_TRACECODE_DISABLED
# define nvgTraceName( ctx, name)
# define nvgTrace( ctx, file)  NULL  // return value
# define nvgTraceComment( ctx, text)
#else
# include <stdio.h>
// @mulle-nanovg@ >>
// Turn on/off command tracing by suppling either a FILE * or NULL.
// returns previous value
MULLE__NANOVG_GLOBAL
FILE *nvgTrace(NVGcontext* ctx, FILE * file);

// Name can be NULL, in which case "vg" will be used in traces
MULLE__NANOVG_GLOBAL
void nvgTraceName(NVGcontext* ctx, char *name);

// Emit an arbitrary comment/demarcation into the trace output.
// Does nothing when tracing is off (ctx->trace == NULL).
MULLE__NANOVG_GLOBAL
void nvgTraceComment(NVGcontext* ctx, const char *text);
// @mulle-nanovg@ <<
#endif

//
// Internal Render API
//
enum NVGtexture {
	NVG_TEXTURE_ALPHA = 0x01,
	NVG_TEXTURE_RGBA = 0x02,
};

struct NVGscissor {
	float xform[6];
	float extent[2];
	// 0: no path clip, otherwise the image id of the clip mask texture.
	// The mask is in viewport pixels and is sampled by the fill shader.
	int clipImage;
};
typedef struct NVGscissor NVGscissor;

MULLE__NANOVG_GLOBAL
void nvgGetScissor(NVGcontext* ctx, NVGscissor *scissor);
MULLE__NANOVG_GLOBAL
void nvgSetScissor(NVGcontext* ctx, NVGscissor *scissor);

struct NVGvertex {
	float x,y,u,v;
};
typedef struct NVGvertex NVGvertex;

struct NVGpath {
	int first;
	int count;
	unsigned char closed;
	int nbevel;
	NVGvertex* fill;
	int nfill;
	NVGvertex* stroke;
	int nstroke;
	int winding;
	int convex;
};
typedef struct NVGpath NVGpath;

struct NVGparams {
	void* userPtr;
	int edgeAntiAlias;
// @mulle-nanovg@ >>
	int clearType;
	int emoji;
	int cStates;
	enum NVGcontextType   contextType;
// @mulle-nanovg@ <<
	int (*renderCreate)(void* uptr);
	int (*renderCreateTexture)(void* uptr, int type, int w, int h, int imageFlags, const unsigned char* data);
	int (*renderDeleteTexture)(void* uptr, int image);
	int (*renderUpdateTexture)(void* uptr, int image, int x, int y, int w, int h, const unsigned char* data);
	int (*renderGetTextureSize)(void* uptr, int image, int* w, int* h);
	void (*renderViewport)(void* uptr, float width, float height, float devicePixelRatio);
	void (*renderCancel)(void* uptr);
	void (*renderFlush)(void* uptr);
	void (*renderFill)(void* uptr, NVGpaint* paint, NVGcompositeOperationState compositeOperation, NVGscissor* scissor, float fringe, const float* bounds, const NVGpath* paths, int npaths);
	void (*renderStroke)(void* uptr, NVGpaint* paint, NVGcompositeOperationState compositeOperation, NVGscissor* scissor, float fringe, float strokeWidth, const NVGpath* paths, int npaths);
	void (*renderTriangles)(void* uptr, NVGpaint* paint, NVGcompositeOperationState compositeOperation, NVGscissor* scissor, const NVGvertex* verts, int nverts, float fringe);
	// Optional. Renders the fill of the paths into a viewport sized mask
	// texture without anti aliasing. When NULL, nvgClipPath does nothing.
	void (*renderClipMask)(void* uptr, int image, int previous, const float* bounds, const NVGpath* paths, int npaths);
	void (*renderDelete)(void* uptr);
// @mulle-nanovg@ >>
	int (*renderDefineTexture)(void* uptr, int w, int h, int type, int flags, void *texture);
	int (*renderForgetTexture)(void* uptr, int image);
	int (*renderGetTextureInfo)(void* uptr, int image, int *type, int *flags, void **texture);
	int (*renderValidatePaintTexture)(void* uptr, int image);
// @mulle-nanovg@ <<
};
typedef struct NVGparams NVGparams;


// Constructor and destructor, called by the render back-end.
MULLE__NANOVG_GLOBAL
NVGcontext* nvgCreateInternal(NVGparams* params);
MULLE__NANOVG_GLOBAL
void nvgDeleteInternal(NVGcontext* ctx);

MULLE__NANOVG_GLOBAL
NVGparams* nvgInternalParams(NVGcontext* ctx);

// Debug function to dump cached path data.
MULLE__NANOVG_GLOBAL
void nvgDebugDumpPathCache(NVGcontext* ctx);

#ifdef _MSC_VER
#pragma warning(pop)
#endif

#define NVG_NOTUSED(v) for (;;) { (void)(1 ? (void)0 : ( (void)(v) ) ); break; }

#ifdef __cplusplus
}
#endif

#endif // NANOVG_H
