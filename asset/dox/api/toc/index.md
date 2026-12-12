# mulle-aex-gl Library Documentation for AI
<!-- Keywords: opengl, gles2, rasterizer, shader, egl, backend, headless -->

## 1. Introduction & Purpose

`mulle-aex-gl` is a [mulle-sde](//github.com/mulle-sde) C library: a from-scratch,
software implementation of **OpenGL ES 2.0** (GLES2). It is a fork of
[Aex-GL](https://github.com/kingletbv/aex-gl) maintained for [MulleUI](https://github.com/MulleUI)
to give it a self-contained GLES2 backend for headless rendering with minimal
external dependencies.

It solves the problem of running GLES2 code (shaders, framebuffer objects,
textures, blending, depth/stencil) **without a GPU, driver, or window system**.
Rendering is done entirely by a software rasterizer and needs nothing but a C
compiler. The library compiles GLSL ES 1.00 shaders itself (hand-written parser)
and executes them against its own register-based shader VM.

Key features at a high level:

- vertex and fragment shader compilation and execution at GLSL ES 1.00 level,
- a 32-bit RGBA software framebuffer,
- 16-/32-bit depth buffering and 8-/16-bit stencil buffering,
- all blending modes, points, lines and triangles, `dFdx()`/`dFdy()`/`fwidth()`,
- 2D and cube-map textures, mipmaps, framebuffer and renderbuffer objects,
- an optional **headless EGL shim** (`libEGL.so`) so the library can stand in for
  a real GLES2 implementation (verified against dEQP-GLES2's mustpass list),
- optional per-context **GPU backends** (Vulkan on Linux, D3D11 on Windows,
  Metal on macOS) behind a single seam; any draw a backend declines falls back
  to the software rasterizer.

Relationship to other libraries: it is a leaf component of the MulleUI GUI stack
and depends on `mulle-core` (for `mulle-thread` synchronization) and
`mulle-cpp-engine` (for the GLSL preprocessor).

## 2. Key Concepts & Design Philosophy

**Software first, GPU optional.** The software rasterizer is the reference and
default path. A GPU backend sits behind one function pointer (`aex_backend::draw_`)
on the current context and is offered every draw; when it returns 0 the software
rasterizer renders that draw instead. A backend can therefore never make the
picture wrong, only faster. See `src/backend/aex_backend.h`.

**One context = all GL state.** `struct gl_es2_context` holds the complete state
of a GLES2 context: default framebuffer, object tables (buffers, textures,
framebuffers, renderbuffers, programs, shaders), rasterizer, and every piece of
GL state. The "current" context is a thread-local slot; when a thread has bound
none, GL calls use one process-wide default context.

**Standard GLES2 names, `aex_` annotation.** The public entry points are declared
through macros in `src/gl/gl_es2_impl_types.h`:

- `GL_ES2_FUNCTION_ID(id)` expands to `aex_gl_es2_##id`, e.g. `glActiveTexture`
  becomes `aex_gl_es2_ActiveTexture`,
- `GL_ES2_DECL_SPEC` becomes `__declspec(dllexport)`/`dllimport` on Windows and
  is empty elsewhere,
- `GL_ES2_DECLARATOR_ATTRIB` is empty.

You can call the `aex_gl_es2_*` names directly (that is what the tests do) or
include `src/GLES2/gl2.h`, which defines the standard GLES2 types and constants
itself and `#define`s every standard `gl*` name onto its `aex_gl_es2_*` entry
point.

**GLSL constants are `GL_ES2_`-prefixed.** The library defines its own constant
set (`GL_ES2_COLOR_BUFFER_BIT`, `GL_ES2_TRIANGLE_STRIP`, `GL_ES2_TEXTURE_2D`,
…) in `src/gl/gl_es2_impl.h`. Note these are **not** the standard `GL_` names;
when you include `src/GLES2/gl2.h` you get the standard `GL_` names, each one a
`#define` onto its `GL_ES2_` counterpart, and should use those.

**Objects are reference-counted through attachments.** Shaders survive
`glDetachShader` while a linked program still references them; textures and
renderbuffers survive deletion while attached to a non-current framebuffer.

## 3. Core API & Data Structures

**Convention:** every signature below is copied from the headers. Functions
declared with `GL_ES2_DECL_SPEC … GL_ES2_FUNCTION_ID(id)(…)` are shown with the
expanded `aex_gl_es2_<id>` name; the declaration specifier is omitted on non-Windows.

### 3.1. `gl_es2_impl.h` — the GLES2 entry points

#### Context bootstrapping (non-standard additions)

```c
int aex_gl_es2_context_init(int num_rgba_bits, int num_stencil_bits,
                            int num_depth_bits, int width, int height);

int aex_gl_es2_context_set_framebuffer_storage(int num_rgba_bits,
                                               int num_stencil_bits,
                                               int num_depth_bits,
                                               int width, int height);
```

`aex_gl_es2_context_init` initializes the current (default) context and its
default framebuffer. `num_rgba_bits` must be 32; `num_stencil_bits` is 0, 8 or
16; `num_depth_bits` is 0, 16 or 32; `width`/`height` are 0…4194303
(`GL_ES2_IMPL_MAX_VIEWPORT_DIMS`). `aex_gl_es2_context_set_framebuffer_storage`
reallocates the storage when the specifications differ from the current context.
Return values (from `sl_defs.h`): `0` success, `-1` invalid argument,
`-2` overflow, `-3` out of memory, `-4` internal error.

#### Backend installation and debug shaders

```c
struct aex_backend *aex_gl_es2_set_backend(struct aex_backend *backend);
void                aex_gl_es2_run_debug_shader(int program);
const char         *aex_gl_es2_get_shader_debug_string(int shader);
```

- `aex_gl_es2_set_backend` installs (or clears with NULL) a GPU backend on the
  current context and returns the previously installed backend. The context does
  not own the backend.
- `aex_gl_es2_run_debug_shader` runs a program built from a shader created with
  `glCreateShader(AEX_GL_DEBUG_SHADER)`.
- `aex_gl_es2_get_shader_debug_string` returns the multi-line output of `dump()`
  calls made by a debug shader, or `""`.

#### The 142 GLES2 core entry points

Grouped by purpose. Each maps name-for-name onto the standard GLES2 function.
State/enable: `Enable`, `Disable`, `IsEnabled`, `GetBooleanv`, `GetIntegerv`,
`GetFloatv`, `GetString`, `GetError`, `Hint`, `Finish`, `Flush`.
Viewport/raster: `Viewport`, `Scissor`, `DepthRangef`, `CullFace`, `FrontFace`,
`LineWidth`, `PolygonOffset`, `SampleCoverage`, `PixelStorei`.
Clear/masks: `Clear`, `ClearColor`, `ClearDepthf`, `ClearStencil`, `ColorMask`,
`DepthMask`, `DepthFunc`.
Blend: `BlendColor`, `BlendEquation`, `BlendEquationSeparate`, `BlendFunc`,
`BlendFuncSeparate`.
Stencil: `StencilFunc`, `StencilFuncSeparate`, `StencilMask`,
`StencilMaskSeparate`, `StencilOp`, `StencilOpSeparate`.
Buffers: `GenBuffers`, `DeleteBuffers`, `BindBuffer`, `BufferData`,
`BufferSubData`, `IsBuffer`, `GetBufferParameteriv`.
Textures: `GenTextures`, `DeleteTextures`, `BindTexture`, `ActiveTexture`,
`TexImage2D`, `TexSubImage2D`, `TexParameterf`, `TexParameterfv`,
`TexParameteri`, `TexParameteriv`, `GetTexParameterfv`, `GetTexParameteriv`,
`GenerateMipmap`, `CompressedTexImage2D`, `CompressedTexSubImage2D`,
`CopyTexImage2D`, `CopyTexSubImage2D`, `IsTexture`.
Framebuffers: `GenFramebuffers`, `DeleteFramebuffers`, `BindFramebuffer`,
`FramebufferTexture2D`, `FramebufferRenderbuffer`, `CheckFramebufferStatus`,
`IsFramebuffer`, `GetFramebufferAttachmentParameteriv`.
Renderbuffers: `GenRenderbuffers`, `DeleteRenderbuffers`, `BindRenderbuffer`,
`RenderbufferStorage`, `IsRenderbuffer`, `GetRenderbufferParameteriv`.
Readback: `ReadPixels`.
Shaders: `CreateShader`, `DeleteShader`, `ShaderSource`, `CompileShader`,
`GetShaderiv`, `GetShaderInfoLog`, `GetShaderSource`, `GetShaderPrecisionFormat`,
`ReleaseShaderCompiler`, `ShaderBinary`, `IsShader`.
Programs: `CreateProgram`, `DeleteProgram`, `AttachShader`, `DetachShader`,
`BindAttribLocation`, `LinkProgram`, `ValidateProgram`, `UseProgram`,
`GetProgramiv`, `GetProgramInfoLog`, `GetAttachedShaders`, `IsProgram`,
`GetActiveAttrib`, `GetActiveUniform`, `GetAttribLocation`, `GetUniformLocation`.
Uniforms: `Uniform1f`, `Uniform1fv`, `Uniform1i`, `Uniform1iv`, `Uniform2f`,
`Uniform2fv`, `Uniform2i`, `Uniform2iv`, `Uniform3f`, `Uniform3fv`, `Uniform3i`,
`Uniform3iv`, `Uniform4f`, `Uniform4fv`, `Uniform4i`, `Uniform4iv`,
`UniformMatrix2fv`, `UniformMatrix3fv`, `UniformMatrix4fv`, `GetUniformfv`,
`GetUniformiv`.
Vertex attributes: `VertexAttrib1f`, `VertexAttrib1fv`, `VertexAttrib2f`,
`VertexAttrib2fv`, `VertexAttrib3f`, `VertexAttrib3fv`, `VertexAttrib4f`,
`VertexAttrib4fv`, `VertexAttribPointer`, `EnableVertexAttribArray`,
`DisableVertexAttribArray`, `GetVertexAttribfv`, `GetVertexAttribiv`,
`GetVertexAttribPointerv`.
Drawing: `DrawArrays`, `DrawElements`.

Representative verbatim signatures (parameter names are as declared):

```c
void        aex_gl_es2_Clear(gl_es2_bitfield mask);
gl_es2_uint aex_gl_es2_CreateShader(gl_es2_enum type);
void        aex_gl_es2_ShaderSource(gl_es2_uint shader, gl_es2_sizei count,
                                    const gl_es2_char *const *string,
                                    const gl_es2_int *length);
void        aex_gl_es2_VertexAttribPointer(gl_es2_uint index, gl_es2_int size,
                                           gl_es2_enum type, gl_es2_boolean normalized,
                                           gl_es2_sizei stride, const void *pointer);
void        aex_gl_es2_DrawArrays(gl_es2_enum mode, gl_es2_int first, gl_es2_sizei count);
void        aex_gl_es2_ReadPixels(gl_es2_int x, gl_es2_int y, gl_es2_sizei width,
                                  gl_es2_sizei height, gl_es2_enum format,
                                  gl_es2_enum type, void *pixels);
```

#### Types and constants (`gl_es2_impl_types.h`, `gl_es2_impl.h`)

```c
typedef uint8_t       gl_es2_ubyte;
typedef unsigned int  gl_es2_enum;
typedef unsigned int  gl_es2_uint;
typedef char          gl_es2_char;
typedef float         gl_es2_float;
typedef long          gl_es2_sizeiptr;  /* int64_t on _WIN64 */
typedef long          gl_es2_intptr;    /* int64_t on _WIN64 */
typedef unsigned int  gl_es2_bitfield;
typedef int           gl_es2_int;
typedef unsigned char gl_es2_boolean;
typedef int           gl_es2_sizei;
```

Implementation limits (reported through `glGet*`): `GL_ES2_IMPL_MAX_NUM_TEXTURE_UNITS`
64, `GL_ES2_IMPL_MAX_NUM_VERTEX_ATTRIBS` 1024, `GL_ES2_IMPL_MAX_DIMENSION`
4194303, `GL_ES2_IMPL_MAX_TEXTURE_LEVEL` 21, `GL_ES2_IMPL_MIN/MAX_LINE_WIDTH` 1/1,
`GL_ES2_IMPL_MIN/MAX_POINT_SIZE` 1/1024, `GL_ES2_IMPL_MAX_VERTEX_UNIFORM_VECTORS`
128, `GL_ES2_IMPL_MAX_FRAGMENT_UNIFORM_VECTORS` 16, `GL_ES2_IMPL_MAX_VARYING_VECTORS` 8.
Useful non-standard constants: `GL_ES2_FRAMEBUFFER_BINDING`,
`GL_ES2_RENDERBUFFER_BINDING`, `AEX_GL_DEBUG_SHADER`.

### 3.2. `gl_es2_context.h` — context lifetime and object structs

Contains the full definition of `struct gl_es2_context` and the public object
structs: `gl_es2_framebuffer`, `gl_es2_framebuffer_attachment`,
`gl_es2_renderbuffer`, `gl_es2_texture`, `gl_es2_texture_unit`, `gl_es2_buffer`,
`gl_es2_program`, `gl_es2_shader`, `gl_es2_program_shader_attachment`. The
enums `gl_es2_framebuffer_attachment_object_type`, `gl_es2_cube_map_face`,
`gl_es2_texture_kind`, `gl_es2_framebuffer_completeness`,
`gl_es2_renderbuffer_format`, `gl_es2_cull_face`, `gl_es2_front_face`, and the
callback type `gl_es2_log_callback` are defined here.

#### Context lifetime API (advanced embedding)

```c
void                   gl_es2_ctx_init(struct gl_es2_context *c);
void                   gl_es2_ctx_cleanup(struct gl_es2_context *c);
int                    gl_es2_ctx_complete_initialization(struct gl_es2_context *c);
struct gl_es2_context *gl_es2_ctx(void);
struct gl_es2_context *gl_es2_ctx_dont_lock(void);
void                   gl_es2_ctx_release(struct gl_es2_context *c);
void                   gl_es2_ctx_get_normalized_scissor_rect(struct gl_es2_context *c,
                                                              uint32_t *left, uint32_t *top,
                                                              uint32_t *right, uint32_t *bottom);
void                   gl_es2_ctx_set_log_callback(struct gl_es2_context *c,
                                                   gl_es2_log_callback callback, void *user_data);
void                   gl_es2_ctx_set_debug_callback(struct gl_es2_context *c,
                                                     gl_es2_log_callback callback, void *user_data);
```

Initialization is split in two so a failed allocation cannot leave a half-built
context: `gl_es2_ctx_init()` never fails and is always safe to clean up;
`gl_es2_ctx_complete_initialization()` allocates and may fail; `gl_es2_ctx_cleanup()`
empties the context but does not free the struct. `gl_es2_ctx()` returns the
current (or lazily created default) context **locked**; the caller must
`gl_es2_ctx_release()` it. `gl_es2_ctx_dont_lock()` is for callers that already
hold the lock. The log callback receives one complete API-log line per GL call;
the debug callback receives one line per recorded GL error. Both run under the
context lock and must not call back into GL.

#### Object lifecycle helpers

```c
void gl_es2_framebuffer_init(struct gl_es2_framebuffer *fb);
void gl_es2_framebuffer_cleanup(struct gl_es2_framebuffer *fb);
int  gl_es2_framebuffer_get_dims(struct gl_es2_framebuffer *fb, int *pwidth, int *pheight);
int  gl_es2_framebuffer_get_bitmap_row_num(struct gl_es2_framebuffer *fa, int y);
enum gl_es2_framebuffer_completeness gl_es2_framebuffer_check_completeness(struct gl_es2_framebuffer *fb);
void gl_es2_framebuffer_attachment_init(struct gl_es2_framebuffer *fb, struct gl_es2_framebuffer_attachment *fa);
void gl_es2_framebuffer_attachment_cleanup(struct gl_es2_framebuffer_attachment *fa);
void gl_es2_framebuffer_attachment_detach(struct gl_es2_framebuffer_attachment *fa);
void gl_es2_framebuffer_attachment_attach_texture(struct gl_es2_framebuffer_attachment *fa, struct gl_es2_texture *tex);
void gl_es2_framebuffer_attachment_attach_renderbuffer(struct gl_es2_framebuffer_attachment *fa, struct gl_es2_renderbuffer *rb);
void gl_es2_framebuffer_attachment_raw_ptr(struct gl_es2_framebuffer_attachment *fa, void **prawptr, size_t *pstride);
struct sampler_2d *gl_es2_framebuffer_attachment_get_texture_sampler_2d(struct gl_es2_framebuffer_attachment *fa);
int  gl_es2_framebuffer_attachment_color_has_alpha(struct gl_es2_framebuffer_attachment *fa);

void gl_es2_renderbuffer_init(struct gl_es2_renderbuffer *rb);
void gl_es2_renderbuffer_cleanup(struct gl_es2_renderbuffer *rb);
void gl_es2_renderbuffer_delete(struct gl_es2_renderbuffer *rb);
void gl_es2_renderbuffer_delete_if_unreferenced(struct gl_es2_renderbuffer *rb);
int  gl_es2_renderbuffer_storage(struct gl_es2_renderbuffer *rb, enum gl_es2_renderbuffer_format format, uint32_t width, uint32_t height);

void gl_es2_texture_init(struct gl_es2_texture *tex);
void gl_es2_texture_update_completeness(struct gl_es2_texture *tex);
void gl_es2_texture_cleanup(struct gl_es2_texture *tex);
void gl_es2_texture_delete(struct gl_es2_texture *tex);
void gl_es2_texture_delete_if_unreferenced(struct gl_es2_texture *tex);
struct sampler_2d *gl_es2_texture_get_sampler_2d_for_cube_map_face(struct gl_es2_texture *tex, enum gl_es2_cube_map_face cube_map_face);

void gl_es2_buffer_init(struct gl_es2_buffer *buf);
void gl_es2_buffer_cleanup(struct gl_es2_buffer *buf);
void gl_es2_program_init(struct gl_es2_program *prog);
void gl_es2_program_cleanup(struct gl_es2_program *prog);
void gl_es2_shader_init(struct gl_es2_shader *shad);
void gl_es2_shader_cleanup(struct gl_es2_shader *shad);

void gl_es2_program_shader_attachment_init(struct gl_es2_program *prog, struct gl_es2_program_shader_attachment *psa);
void gl_es2_program_shader_attachment_cleanup(struct gl_es2_program_shader_attachment *psa);
void gl_es2_program_shader_attachment_detach(struct gl_es2_program_shader_attachment *psa);
void gl_es2_program_shader_attachment_attach(struct gl_es2_program_shader_attachment *psa, struct gl_es2_shader *shad);

struct gl_es2_program *gl_es2_context_get_program(struct gl_es2_context *c, gl_es2_uint name);
struct gl_es2_shader  *gl_es2_context_get_shader(struct gl_es2_context *c, gl_es2_uint name);
```

### 3.3. `thread_context.h` — binding the current context

```c
struct gl_es2_context *tc_get_context(void);
void                   tc_set_context(struct gl_es2_context *pctx);
struct gl_es2_context *tc_get_default_context(void);
int                    tc_get_api(void);
void                   tc_set_api(int api);
```

The current context is a thread-local slot. `tc_set_context(NULL)` makes GL calls
fall back to the process-wide default context. API constants:
`TC_OPENGL_NO_API`, `TC_OPENGL_ES_API`, `TC_OPENGL_ES2_API`, `TC_OPENGL_VG_API`.

### 3.4. `aex_backend.h` — the GPU seam

```c
struct aex_backend
{
   void *data_;
   int  (*draw_)(struct aex_backend *backend, struct aex_draw_params *params);
   int  (*flush_)(struct aex_backend *backend);
   int  (*sync_)(struct aex_backend *backend);
   void (*discard_)(struct aex_backend *backend, void *rgba, size_t stride,
                    unsigned int width, unsigned int height,
                    unsigned int mask, float clear_depth,
                    unsigned int clear_stencil, unsigned long generation);
};
```

`draw_` returns 1 if the backend handled the draw, 0 to decline (the context then
uses the software rasterizer). `flush_` ensures the CPU-side framebuffer buffers
are current before a read. `sync_` waits for GPU completion without readback.
`discard_` invalidates deferred output about to be overwritten. The attachment
bits `aex_clear_color`, `aex_clear_depth`, `aex_clear_stencil` flag a `discard_`
mask. Backends read non-per-draw state (textures, program, buffers) from the
context they were installed on; `struct aex_draw_params` carries everything
per-draw.

### 3.5. GPU backend implementations

`aex_vulkan_backend.h` (Linux, present when `<vulkan/vulkan.h>` exists):

```c
struct aex_backend *aex_vulkan_backend_create(void);
void                aex_vulkan_backend_destroy(struct aex_backend *backend);
int                 aex_vulkan_backend_describe(struct aex_backend *backend,
                                                char *device_name, size_t device_name_size,
                                                int *pdevice_type, uint32_t *papi_version);
int                 aex_vulkan_backend_probe_clear(struct aex_backend *backend,
                                                   unsigned int width, unsigned int height,
                                                   unsigned char r, unsigned char g,
                                                   unsigned char b, unsigned char a);
```

`aex_d3d11_backend.h` (Windows only; `create` returns NULL elsewhere):

```c
struct aex_backend *aex_d3d11_backend_create(void);
void                aex_d3d11_backend_destroy(struct aex_backend *backend);
int                 aex_d3d11_backend_describe(struct aex_backend *backend,
                                               char *adapter_name, size_t adapter_name_size,
                                               int *pdriver, int *pfeature_level);
int                 aex_d3d11_backend_probe_clear(struct aex_backend *backend,
                                                  unsigned int width, unsigned int height,
                                                  unsigned char r, unsigned char g,
                                                  unsigned char b, unsigned char a);
int                 aex_d3d11_backend_probe_triangle(struct aex_backend *backend,
                                                     unsigned int width, unsigned int height,
                                                     const float positions[6],
                                                     unsigned char r, unsigned char g,
                                                     unsigned char b, unsigned char a,
                                                     unsigned char *rgba_out);
```

`aex_metal_backend.h` (macOS only; `create` returns NULL elsewhere; the device
code is Objective-C behind this pure-C seam):

```c
struct aex_backend *aex_metal_backend_create(void);
void                aex_metal_backend_destroy(struct aex_backend *backend);
int                 aex_metal_backend_describe(struct aex_backend *backend,
                                               char *device_name, size_t device_name_size,
                                               int *pdevice_type);
int                 aex_metal_backend_probe_clear(struct aex_backend *backend,
                                                  unsigned int width, unsigned int height,
                                                  unsigned char r, unsigned char g,
                                                  unsigned char b, unsigned char a);
int                 aex_metal_backend_probe_triangle(struct aex_backend *backend,
                                                     unsigned int width, unsigned int height,
                                                     const float positions[6],
                                                     unsigned char r, unsigned char g,
                                                     unsigned char b, unsigned char a,
                                                     unsigned char *rgba_out);
```

No build switch selects a backend; each `create()` returns NULL where it cannot
run, which the caller reads as "no GPU backend".

### 3.6. `egl_impl.h` — opt-in headless EGL shim

Compiled only with `-DAEX_EGL=ON`. Implements one fixed config (RGBA8, 32-bit
depth, 8-bit stencil), pbuffer and surfaceless contexts, and a complete
`eglGetProcAddress` table for the 142 GLES2 entry points. It is an adapter for
headless test suites (piglit, dEQP), not a general EGL. Signatures are the
standard EGL ones, e.g.:

```c
EGLDisplay  eglGetDisplay(EGLNativeDisplayType display_id);
EGLBoolean  eglInitialize(EGLDisplay dpy, EGLint *major, EGLint *minor);
EGLBoolean  eglChooseConfig(EGLDisplay dpy, const EGLint *attrib_list, EGLConfig *configs, EGLint config_size, EGLint *num_config);
EGLContext  eglCreateContext(EGLDisplay dpy, EGLConfig config, EGLContext share_context, const EGLint *attrib_list);
EGLBoolean  eglMakeCurrent(EGLDisplay dpy, EGLSurface draw, EGLSurface read, EGLContext ctx);
EGLSurface  eglCreatePbufferSurface(EGLDisplay dpy, EGLConfig config, const EGLint *attrib_list);
__eglMustCastToProperFunctionPointerType eglGetProcAddress(const char *procname);
```

Also declares `eglTerminate`, `eglQueryString`, `eglGetConfigs`,
`eglGetConfigAttrib`, `eglDestroyContext`, `eglGetCurrentContext`,
`eglGetCurrentDisplay`, `eglQueryContext`, `eglCreateWindowSurface`,
`eglCreatePixmapSurface`, `eglDestroySurface`, `eglQuerySurface`,
`eglGetCurrentSurface`, `eglSwapBuffers`, `eglSwapInterval`, `eglGetError`,
`eglBindAPI`, `eglQueryAPI`, `eglReleaseThread`, `eglWaitGL`, `eglWaitClient`,
`eglWaitNative`. Window/pixmap surfaces and share groups are refused, not faked;
`eglSwapBuffers` is a successful no-op.

### 3.7. `gl_es2_caps.h` — capability tables

```c
struct gl_es2_cap_string_row { gl_es2_enum name_; const char *value_; };
struct gl_es2_cap_row { gl_es2_enum pname_; unsigned int count_; gl_es2_int values_[4]; };

const char *gl_es2_caps_string(gl_es2_enum name);
const struct gl_es2_cap_row *gl_es2_caps_for_pname(gl_es2_enum pname);
size_t gl_es2_caps_string_row_count(void);
const struct gl_es2_cap_string_row *gl_es2_caps_string_row_at(size_t index);
size_t gl_es2_caps_row_count(void);
const struct gl_es2_cap_row *gl_es2_caps_row_at(size_t index);
const char *gl_es2_caps_extensions(void);
int gl_es2_caps_has_extension(const char *gl_extension_name);
```

Capabilities are global to the implementation (independent of context/backend,
since the feature set never changes). The advertised extension set is
`GL_OES_depth24`, `GL_OES_depth32`, `GL_OES_element_index_uint`,
`GL_OES_fbo_render_mipmap`, `GL_OES_rgb8_rgba8`, `GL_OES_standard_derivatives`.

### 3.8. `GLES2/gl2.h` — standard-name compatibility header

Self-contained: defines the GLES2 types (`GLenum`, `GLuint`, …) and all 302
core `GL_` constants, each constant a `#define` onto its `GL_ES2_*` counterpart
in `src/gl/gl_es2_impl.h`. No Khronos header is involved. It then `#define`s
each standard `gl*` name onto its `aex_gl_es2_*` entry point, e.g.
`#define glClear aex_gl_es2_Clear`. The header itself is the source of truth for
the proc table (test `113-egl-proc-table` reads these `#define`s).
`GLES2/gl2ext.h` adds the tokens of the six supported `GL_OES_*` extensions.

### 3.9. `glsl_es1_compiler.h`, `gl_es_1.h`, `sl_defs.h` — GLSL front end

Low-level access to the hand-written GLSL ES 1.00 compiler:

```c
void glsl_es1_compiler_init(struct glsl_es1_compiler *compiler);
void glsl_es1_compiler_cleanup(struct glsl_es1_compiler *compiler);
int  glsl_es1_compiler_define_macro(struct glsl_es1_compiler *cc, const char *name, const char *replacement);
enum glsl_es1_compiler_result glsl_es1_compile_builtin_prologue(struct glsl_es1_compiler *cc, const char *glsl_input_text);
enum glsl_es1_compiler_result glsl_es1_compiler_compile_mem(struct glsl_es1_compiler *cc,
                                                            const char *glsl_input_filename,
                                                            const char *glsl_input_text,
                                                            size_t glsl_input_text_len);
const char *sl_err_str(int sl_err_code);
```

`enum glsl_es1_compiler_result` is one of `GLSL_ES1_R_SUCCESS`, `GLSL_ES1_R_NEED_INPUT`,
`GLSL_ES1_R_NEW_INCLUDE`, `GLSL_ES1_R_OLD_INCLUDE`, `GLSL_ES1_R_HAVE_ERRORS`,
`GLSL_ES1_R_FAILED`. Error codes `SL_ERR_*` are defined in `sl_defs.h`.

### 3.10. `mulle-aex-gl.h` — library version

```c
#define MULLE__AEX__GL_VERSION  ((0UL << 20) | (0 << 8) | 1)
unsigned int mulle_aex_gl_get_version_major(void);
unsigned int mulle_aex_gl_get_version_minor(void);
unsigned int mulle_aex_gl_get_version_patch(void);
uint32_t     mulle_aex_gl_get_version(void);
```

Other exported headers (`aex_draw_params.h`, `aex_attrib_fetch.h`,
`aex_uniform_pack.h`, the emitter headers `aex_hlsl_emitter.h`,
`aex_msl_emitter.h`, `aex_spirv_emitter.h`, the rasterizer/compiler internals)
are built and installed but are implementation detail; consumer code should use
the GLES2 entry points above.

## 4. Performance Characteristics

- **Software rendering is the default and slowest path.** It is a correct
  reference implementation, not optimized for speed. Prefer a GPU backend when a
  device is available and the draw is in the backend's supported subset.
- **GPU backends decline rather than fail.** A declined draw costs a CPU
  fallback for that draw only; the output stays correct.
- **Object lookup** is via named-object tables backed by a range allocator, so
  `glBind*`/name resolution is effectively O(1).
- **Framebuffer readback** (`glReadPixels`) and any operation that reads the
  attachments force a backend `flush_` first; a deferred GPU render target is
  copied back to the CPU at that point.
- **Shader compilation** runs the hand-written parser/VM; two fixed depth bounds
  apply (`GLSL_ES1_MAX_PARSE_DEPTH` 200, `GLSL_ES1_MAX_EXPRESSION_DEPTH` 4096)
  and an over-deep shader reports "expression is nested too deep".
- **Thread-safety:** GL calls on one context serialize through the context's own
  `mulle_thread_mutex_t` (`gl_es2_ctx()` takes it, `gl_es2_ctx_release()` returns
  it). The same context may be bound on multiple threads, but do not
  `gl_es2_ctx_cleanup()` a context another thread is using. The EGL shim assumes
  the ordinary EGL rule that a context is current on at most one thread at a
  time.

## 5. AI Usage Recommendations & Patterns

**Best practices**

- Call `aex_gl_es2_context_init(32, stencil_bits, depth_bits, width, height)`
  once before any other GL call, and check its return value.
- Use the standard GLES2 lifecycle: `glCreateShader` → `glShaderSource` →
  `glCompileShader` → check `GL_ES2_COMPILE_STATUS` → `glCreateProgram` →
  `glAttachShader` → (optionally `glBindAttribLocation`) → `glLinkProgram` →
  check `GL_ES2_LINK_STATUS` → `glUseProgram`.
- Include `src/GLES2/gl2.h` if you want the standard `gl*`/`GL_*` names; stay on
  the raw `aex_gl_es2_*`/`GL_ES2_*` names if you prefer the annotated form. Do
  not mix the two constant styles in one expression.
- For a custom context, follow the documented order:
  `calloc` → `gl_es2_ctx_init` → `gl_es2_ctx_complete_initialization` →
  `tc_set_context` → `aex_gl_es2_context_init` → GL calls → `tc_set_context(NULL)`
  → `gl_es2_ctx_cleanup` → `free`.
- To use a GPU, `aex_gl_es2_set_backend(aex_vulkan_backend_create())` (or d3d11/
  metal); a NULL return means the software path is used, so no conditional
  compilation is needed.

**Common pitfalls**

- `aex_gl_es2_context_init`'s first argument is the RGBA bit count and **must be
  32**; the parameter order is `(rgba, stencil, depth, width, height)`.
- The `GL_ES2_*` constants are **not** the standard `GL_*` constants; e.g. clear
  with `GL_ES2_COLOR_BUFFER_BIT`, not `GL_COLOR_BUFFER_BIT`, when not including
  `gl2.h`.
- `gl_es2_ctx()` returns a **locked** context; always pair it with
  `gl_es2_ctx_release()`. Never call the context-locked callbacks back into GL.
- A GPU backend is **not owned** by the context; the caller destroys it with the
  matching `*_destroy()` and may restore the previous backend with the value
  `aex_gl_es2_set_backend` returns.
- `glReadPixels` supports a fixed set of `(format, type)` pairs (see
  `src/gl/gl_es2_format.c`); `GL_LUMINANCE`/`GL_LUMINANCE_ALPHA` can be uploaded
  but are not readable.
- The EGL shim exports nothing in a default build; probe weakly for `eglGetDisplay`
  if you link against a possibly-default build.
- Depth textures, packed depth/stencil, float textures and MSAA are deliberately
  absent — see `LIMITATIONS.md` before reporting a bug.

**Idiomatic usage:** run everything from the `test/` directory with
`mulle-sde test run <file>.c`; tests are the reference for intended behavior. The
`demo/` project compiles the library sources directly and shows windowed
(SDL3) and headless (`nanovg`) usage.

## 6. Integration Examples

### Example 1: Headless clear and readback

```c
#include <mulle-aex-gl/gl_es2_impl.h>

#include <stdio.h>


int   main( int argc, char *argv[])
{
   unsigned char   pixel[ 4];
   int             r;

   r = aex_gl_es2_context_init( 32, 16, 32, 16, 16);
   if( r)
   {
      fprintf( stderr, "aex_gl_es2_context_init failed: %d\n", r);
      return( 1);
   }

   aex_gl_es2_ClearColor( 0.0f, 0.0f, 1.0f, 1.0f);
   aex_gl_es2_Clear( GL_ES2_COLOR_BUFFER_BIT |
                     GL_ES2_DEPTH_BUFFER_BIT |
                     GL_ES2_STENCIL_BUFFER_BIT);
   aex_gl_es2_ReadPixels( 0, 0, 1, 1, GL_ES2_RGBA, GL_ES2_UNSIGNED_BYTE, pixel);

   printf( "pixel: %u %u %u %u\n", pixel[ 0], pixel[ 1], pixel[ 2], pixel[ 3]);
   return( 0);
}
```

### Example 2: Compile a shader program and draw a triangle

```c
#include <mulle-aex-gl/gl_es2_impl.h>

#include <stdio.h>


int   main( int argc, char *argv[])
{
   static const char   *vertex_source =
      "#version 100\n"
      "attribute vec2 aPos;\n"
      "void main()\n"
      "{\n"
      "   gl_Position = vec4( aPos, 0.0, 1.0);\n"
      "}\n";
   static const char   *fragment_source =
      "#version 100\n"
      "precision mediump float;\n"
      "void main()\n"
      "{\n"
      "   gl_FragColor = vec4( 1.0, 0.0, 0.0, 1.0);\n"
      "}\n";
   static const float   vertices[ 6] =
      { -1.0f, -1.0f,  1.0f, -1.0f,  0.0f, 1.0f };
   gl_es2_uint          program;
   gl_es2_uint          vertex_shader;
   gl_es2_uint          fragment_shader;
   gl_es2_uint          buffer;
   int                  r;

   r = aex_gl_es2_context_init( 32, 16, 32, 64, 64);
   if( r)
      return( 1);

   vertex_shader = aex_gl_es2_CreateShader( GL_ES2_VERTEX_SHADER);
   aex_gl_es2_ShaderSource( vertex_shader, 1, &vertex_source, NULL);
   aex_gl_es2_CompileShader( vertex_shader);

   fragment_shader = aex_gl_es2_CreateShader( GL_ES2_FRAGMENT_SHADER);
   aex_gl_es2_ShaderSource( fragment_shader, 1, &fragment_source, NULL);
   aex_gl_es2_CompileShader( fragment_shader);

   program = aex_gl_es2_CreateProgram();
   aex_gl_es2_AttachShader( program, vertex_shader);
   aex_gl_es2_AttachShader( program, fragment_shader);
   aex_gl_es2_BindAttribLocation( program, 0, "aPos");
   aex_gl_es2_LinkProgram( program);
   aex_gl_es2_UseProgram( program);

   aex_gl_es2_GenBuffers( 1, &buffer);
   aex_gl_es2_BindBuffer( GL_ES2_ARRAY_BUFFER, buffer);
   aex_gl_es2_BufferData( GL_ES2_ARRAY_BUFFER, sizeof( vertices),
                          vertices, GL_ES2_STATIC_DRAW);

   aex_gl_es2_EnableVertexAttribArray( 0);
   aex_gl_es2_VertexAttribPointer( 0, 2, GL_ES2_FLOAT, GL_ES2_FALSE, 0, NULL);

   aex_gl_es2_Viewport( 0, 0, 64, 64);
   aex_gl_es2_ClearColor( 0.0f, 0.0f, 0.0f, 1.0f);
   aex_gl_es2_Clear( GL_ES2_COLOR_BUFFER_BIT);
   aex_gl_es2_DrawArrays( GL_ES2_TRIANGLES, 0, 3);

   return( 0);
}
```

### Example 3: Use a GPU backend when one exists, else the software path

```c
#include <mulle-aex-gl/gl_es2_impl.h>
#include <mulle-aex-gl/aex_backend.h>
#include <mulle-aex-gl/aex_vulkan_backend.h>

#include <stddef.h>


int   main( int argc, char *argv[])
{
   struct aex_backend   *backend;

   aex_gl_es2_context_init( 32, 0, 16, 640, 480);

   /* returns NULL if no usable Vulkan device -> pure software */
   backend = aex_vulkan_backend_create();
   aex_gl_es2_set_backend( backend);

   /* ... GL calls; declines fall back to the software rasterizer ... */

   aex_gl_es2_set_backend( NULL);   /* restore the pure software path */
   aex_vulkan_backend_destroy( backend);
   return( 0);
}
```

### Example 4: Compile a shader through the low-level GLSL front end

```c
#include <mulle-aex-gl/glsl_es1_compiler.h>

#include <stdio.h>
#include <string.h>


int   main( int argc, char *argv[])
{
   struct glsl_es1_compiler        compiler;
   enum glsl_es1_compiler_result   result;
   const char                     *source;

   source = "#version 100\nprecision mediump float;\n"
            "void main() { gl_FragColor = vec4( 1.0); }\n";

   glsl_es1_compiler_init( &compiler);
   result = glsl_es1_compiler_compile_mem( &compiler, "shader.glsl", source, strlen( source));

   if( result == GLSL_ES1_R_HAVE_ERRORS)
      fprintf( stderr, "shader has errors\n");

   glsl_es1_compiler_cleanup( &compiler);
   return( result == GLSL_ES1_R_HAVE_ERRORS);
}
```

## 7. Dependencies

Direct `mulle-sde` library dependencies (from `.mulle/*/sourcetree/config`):

- `mulle-core` — provides `mulle-thread` (context locking) and the C base macros.
- `mulle-cpp-engine` — the C preprocessor engine used by the GLSL ES 1.00 front end
  (`mulle-cpp-lexer` comes in transitively with it).

Platform system libraries (declared as `none` nodes, no headers/import):

- `vulkan` — Vulkan loader, used on Linux when the Vulkan headers are present.
- `d3d11` and `d3dcompiler` — Windows only, for the D3D11 backend.
- `m` — the C math library.
