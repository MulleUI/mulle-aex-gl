/* Copyright 2024 Kinglet B.V.
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 * http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#include "aex_d3d11_backend.h"

#if defined( _WIN32) || defined( __CYGWIN__)

#ifndef STDIO_H_INCLUDED
#define STDIO_H_INCLUDED
#include <stdio.h>
#endif

#ifndef STDLIB_H_INCLUDED
#define STDLIB_H_INCLUDED
#include <stdlib.h>
#endif

#ifndef STRING_H_INCLUDED
#define STRING_H_INCLUDED
#include <string.h>
#endif

/* Enable the C (vtable) form of the COM interfaces, so ID3D11Device_* and
 * friends are callable macros rather than C++ methods. */
#ifndef COBJMACROS
#define COBJMACROS
#endif

#include <d3d11.h>
#include <dxgi.h>
#include <d3dcompiler.h>

#include "aex_hlsl_emitter.h"
#include "aex_attrib_fetch.h"
#include "primitive_assembly.h"
#include "attrib_set.h"
#include "sl_shader.h"
#include "sl_uniforms.h"
#include "sampler_2d.h"

/* The backend's private state hangs off aex_backend::data_. */
/* A compiled pipeline for one program: the vertex and pixel shaders, their
 * input layout, and the topology-independent data that lets us skip HLSL
 * translation, D3DCompile and input-layout creation on every draw. Keyed by the
 * program's shader pointers, which are stable for the life of a program. */
struct aex_d3d11_pipeline {
  struct sl_shader *vs_sh_;
  struct sl_shader *fs_sh_;
  ID3D11VertexShader *vs_;
  ID3D11PixelShader *ps_;
  ID3D11InputLayout *layout_;
  struct aex_d3d11_pipeline *next_;
};

struct aex_d3d11_backend {
  ID3D11Device *device_;
  ID3D11DeviceContext *context_;

  /* Compiled pipelines, one per program, so a program pays the HLSL compile cost
   * once rather than per draw. */
  struct aex_d3d11_pipeline *pipelines_;

  /* Persistent offscreen target, depth-stencil and staging textures, recreated
   * only when the framebuffer size changes. */
  ID3D11Texture2D *target_;
  ID3D11RenderTargetView *rtv_;
  ID3D11Texture2D *staging_;
  ID3D11Texture2D *dstex_;
  ID3D11DepthStencilView *dsv_;
  ID3D11Texture2D *dsstaging_;
  unsigned int target_width_;
  unsigned int target_height_;

  /* Deferred-readback state. The persistent target holds the current logical
   * framebuffer contents; the CPU-side rgba_/zbuf_/stencil_buf_ may be stale
   * until a flush reads them back. target_valid_ is set once a draw has rendered
   * into the target; target_gen_ is the framebuffer content generation it
   * corresponds to. dirty_ means the target has output not yet copied back to
   * the CPU buffers. rb_* remembers the buffers/strides of the last draw so the
   * flush can write them. */
  int target_valid_;
  int dirty_;
  unsigned long target_gen_;
  uint8_t *rb_rgba_;
  size_t rb_rgba_stride_;
  uint8_t *rb_zbuf_;
  size_t rb_zbuf_stride_;
  size_t rb_zbuf_step_;
  uint8_t *rb_stencil_;
  size_t rb_stencil_stride_;
  size_t rb_stencil_step_;
  uint32_t rb_max_z_;
  unsigned int rb_width_;
  unsigned int rb_height_;

  /* Diagnostics: what we actually got from D3D11CreateDevice. */
  int driver_type_;
  int feature_level_;

  /* Persistent per-draw objects, recreated only when their size grows. The
   * vertex buffer holds the packed attribute data, the constant buffer the
   * program's uniforms; both are DEFAULT-usage so they can be updated in place
   * with UpdateSubresource instead of being recreated each draw. */
  ID3D11Buffer *vb_;
  UINT vb_capacity_;
  ID3D11Buffer *cb_;
  UINT cb_capacity_;

  /* Cached pipeline state objects, reused while the draw params that determine
   * them are unchanged. Each stores the signature it was built from. */
  ID3D11RasterizerState *rs_;
  int rs_valid_;
  int rs_orient_;
  ID3D11BlendState *bs_;
  int bs_valid_;
  D3D11_BLEND_DESC bs_sig_;
  ID3D11DepthStencilState *ds_;
  int ds_valid_;
  D3D11_DEPTH_STENCIL_DESC ds_sig_;
};

/* Find or build the compiled pipeline for this program. Returns NULL on failure
 * (caller declines to software). The returned pipeline is owned by the backend. */
static struct aex_d3d11_pipeline *get_pipeline(struct aex_d3d11_backend *bd,
                                               struct aex_draw_params *params);

static struct aex_d3d11_backend *d3d11_data(struct aex_backend *backend) {
  return (struct aex_d3d11_backend *) backend->data_;
}

static ID3DBlob *d3d11_compile_hlsl(const char *hlsl, const char *entry,
                                    const char *profile);

/* Return the declaration-order index among the vertex shader's attributes for the
 * attribute named `name`, or -1 if the shader has no such attribute. This is the
 * order the HLSL emitter assigns TEXCOORD<n> semantics (see emit_main), so the
 * input layout the backend builds lines up with the emitted vertex main. */
/* Declaration order of the vertex attribute whose first register is `reg`, among
 * the VS attributes (which the emitter numbers TEXCOORD0.. in declaration order).
 * Matching is by register, not by name: the attribute set's names are not
 * populated (names live in the program's binding table), so a name lookup is
 * unreliable. The column descriptor's register_ is one of the attribute's global
 * registers, so we find which attribute owns it. Returns -1 if not found. */
static int attr_decl_order(struct sl_shader *vs, int reg) {
  struct sl_variable *v;
  int n = 0;
  if (!vs) return -1;
  v = vs->cu_.global_frame_.variables_;
  if (!v) return -1;
  do {
    struct sl_type *t = v->type_;
    int q = 0;
    while (t && t->kind_ == sltk_qualifier) { q |= t->qualifiers_; t = t->derived_type_; }
    if ((q & SL_TYPE_QUALIFIER_ATTRIBUTE) && v->name_ &&
        v->reg_alloc_.kind_ != slrak_void) {
      /* Does this attribute own register `reg`? */
      int owned = 0;
      int nregs = 1;
      switch (v->reg_alloc_.kind_) {
        case slrak_vec2: nregs = 2; break;
        case slrak_vec3: nregs = 3; break;
        case slrak_vec4: nregs = 4; break;
        case slrak_mat2: nregs = 4; break;
        case slrak_mat3: nregs = 9; break;
        case slrak_mat4: nregs = 16; break;
        default: nregs = 1; break;
      }
      if (nregs > 16) nregs = 16;
      {
        int i;
        for (i = 0; i < nregs; i++) {
          if (v->reg_alloc_.v_.regs_[i] == reg) { owned = 1; break; }
        }
      }
      if (owned) return n;
      n++;
    }
    v = v->chain_;
  } while (v != vs->cu_.global_frame_.variables_);
  return -1;
}

/* Pack the program uniform table into a D3D11 constant buffer image: one 16-byte
 * slot per uniform location, in location order (the same order the emitter
 * declares the cbuffer members). GLSL slab storage is `words` 32-bit words wide
 * (vec2 = 2, vec3 = 3, float = 1); the rest of the 16-byte slot is zero. Returns
 * a malloc'd buffer of *pbytes bytes in *pdata, or NULL on failure / empty table.
 * Callers must have already validated that every location is a placeable kind. */
static float *pack_cbuffer(struct sl_uniform_table *ut, size_t *pbytes) {
  size_t num_locations = 0;
  size_t max_name_length = 0;
  char *name_buf;
  float *data;
  size_t loc;
  size_t slot = 0;
  size_t total_slots = 0;
  int r;

  *pbytes = 0;
  if (!ut) return NULL;
  if (sl_uniform_table_num_locations(ut, &num_locations)) return NULL;
  if (!num_locations) return NULL;
  if (sl_uniform_table_max_name_length(ut, &max_name_length)) return NULL;

  name_buf = (char *) malloc(max_name_length + 1);
  if (!name_buf) return NULL;

  /* First pass: total number of 16-byte slots (a matrix takes one per column),
   * skipping builtin gl_* uniforms, so we allocate exactly once. */
  for (loc = 0; loc < num_locations; loc++) {
    sl_reg_alloc_kind_t kind = slrak_void;
    size_t name_length = 0;
    size_t slots = 0;
    r = sl_uniform_get_location_info(ut, loc, NULL, &kind, &name_length, name_buf, NULL, NULL);
    if (r) { free(name_buf); return NULL; }
    name_buf[name_length] = 0;
    if (!strncmp(name_buf, "gl_", 3)) continue;
    if (aex_hlsl_uniform_kind_info((int) kind, NULL, &slots, NULL)) { free(name_buf); return NULL; }
    total_slots += slots;
  }
  if (!total_slots) { free(name_buf); return NULL; }

  data = (float *) calloc(total_slots, 16);

  /* Second pass: fill. Same iteration/skip rule as emit_cbuffer, so member N in
   * the cbuffer is at byte N*16 here. A matrix is column-major (matching HLSL's
   * default cbuffer matrix packing): each column occupies one 16-byte slot, the
   * column's words first, the rest of the slot zero. */
  for (loc = 0; loc < num_locations; loc++) {
    void *slab = NULL;
    sl_reg_alloc_kind_t kind = slrak_void;
    size_t name_length = 0;
    size_t words = 0;
    size_t slots = 0;
    size_t col;
    r = sl_uniform_get_location_info(ut, loc, &slab, &kind, &name_length, name_buf, NULL, NULL);
    if (r) { free(data); free(name_buf); return NULL; }
    name_buf[name_length] = 0;
    if (!strncmp(name_buf, "gl_", 3)) continue;
    if (aex_hlsl_uniform_kind_info((int) kind, &words, &slots, NULL)) { free(data); free(name_buf); return NULL; }
    {
      size_t words_per_slot = words / slots;
      for (col = 0; col < slots; col++) {
        size_t w;
        for (w = 0; w < words_per_slot; w++) {
          ((uint32_t *) (data + (slot + col) * 4))[w] =
            ((const uint32_t *) slab)[col * words_per_slot + w];
        }
      }
    }
    slot += slots;
  }
  free(name_buf);
  *pbytes = slot * 16;
  return data;
}

/* --- GL state -> D3D11 state-object mappings ------------------------------ */

static D3D11_BLEND blend_func_d3d(blend_func_t f) {
  switch (f) {
    case BF_ZERO: return D3D11_BLEND_ZERO;
    case BF_ONE: return D3D11_BLEND_ONE;
    case BF_SRC_COLOR: return D3D11_BLEND_SRC_COLOR;
    case BF_ONE_MINUS_SRC_COLOR: return D3D11_BLEND_INV_SRC_COLOR;
    case BF_DST_COLOR: return D3D11_BLEND_DEST_COLOR;
    case BF_ONE_MINUS_DST_COLOR: return D3D11_BLEND_INV_DEST_COLOR;
    case BF_SRC_ALPHA: return D3D11_BLEND_SRC_ALPHA;
    case BF_ONE_MINUS_SRC_ALPHA: return D3D11_BLEND_INV_SRC_ALPHA;
    case BF_DST_ALPHA: return D3D11_BLEND_DEST_ALPHA;
    case BF_ONE_MINUS_DST_ALPHA: return D3D11_BLEND_INV_DEST_ALPHA;
    case BF_CONSTANT_COLOR: return D3D11_BLEND_BLEND_FACTOR;
    case BF_ONE_MINUS_CONSTANT_COLOR: return D3D11_BLEND_INV_BLEND_FACTOR;
    case BF_CONSTANT_ALPHA: return D3D11_BLEND_BLEND_FACTOR;
    case BF_ONE_MINUS_CONSTANT_ALPHA: return D3D11_BLEND_INV_BLEND_FACTOR;
    case BF_SRC_ALPHA_SATURATE: return D3D11_BLEND_SRC_ALPHA_SAT;
    default: return D3D11_BLEND_ONE;
  }
}

static D3D11_BLEND_OP blend_eq_d3d(blend_eq_t e) {
  switch (e) {
    case BEQ_FUNC_ADD: return D3D11_BLEND_OP_ADD;
    case BEQ_FUNC_SUBTRACT: return D3D11_BLEND_OP_SUBTRACT;
    case BEQ_FUNC_REVERSE_SUBTRACT: return D3D11_BLEND_OP_REV_SUBTRACT;
    default: return D3D11_BLEND_OP_ADD;
  }
}

static D3D11_COMPARISON_FUNC zbuf_func_d3d(primitive_assembly_zbuf_func_t f) {
  switch (f) {
    case PAZF_NEVER: return D3D11_COMPARISON_NEVER;
    case PAZF_LESS: return D3D11_COMPARISON_LESS;
    case PAZF_EQUAL: return D3D11_COMPARISON_EQUAL;
    case PAZF_LEQUAL: return D3D11_COMPARISON_LESS_EQUAL;
    case PAZF_GREATER: return D3D11_COMPARISON_GREATER;
    case PAZF_NOTEQUAL: return D3D11_COMPARISON_NOT_EQUAL;
    case PAZF_GEQUAL: return D3D11_COMPARISON_GREATER_EQUAL;
    case PAZF_ALWAYS: return D3D11_COMPARISON_ALWAYS;
    default: return D3D11_COMPARISON_ALWAYS;
  }
}

static D3D11_COMPARISON_FUNC stencil_func_d3d(primitive_assembly_stencil_func_t f) {
  switch (f) {
    case PASF_EQUAL: return D3D11_COMPARISON_EQUAL;
    case PASF_NOTEQUAL: return D3D11_COMPARISON_NOT_EQUAL;
    case PASF_LESS: return D3D11_COMPARISON_LESS;
    case PASF_GREATER: return D3D11_COMPARISON_GREATER;
    case PASF_LEQUAL: return D3D11_COMPARISON_LESS_EQUAL;
    case PASF_GEQUAL: return D3D11_COMPARISON_GREATER_EQUAL;
    case PASF_ALWAYS: return D3D11_COMPARISON_ALWAYS;
    case PASF_NEVER: return D3D11_COMPARISON_NEVER;
    default: return D3D11_COMPARISON_ALWAYS;
  }
}

static D3D11_STENCIL_OP stencil_op_d3d(primitive_assembly_stencil_op_t o) {
  switch (o) {
    case PASO_ZERO: return D3D11_STENCIL_OP_ZERO;
    case PASO_REPLACE: return D3D11_STENCIL_OP_REPLACE;
    case PASO_INCR: return D3D11_STENCIL_OP_INCR_SAT;
    case PASO_DECR: return D3D11_STENCIL_OP_DECR_SAT;
    case PASO_INCR_WRAP: return D3D11_STENCIL_OP_INCR;
    case PASO_DECR_WRAP: return D3D11_STENCIL_OP_DECR;
    case PASO_KEEP: return D3D11_STENCIL_OP_KEEP;
    case PASO_INVERT: return D3D11_STENCIL_OP_INVERT;
    default: return D3D11_STENCIL_OP_KEEP;
  }
}

/* Cached rasterizer state: rebuilt only when the cull mode (from the permitted
 * orientations) changes. Scissor is enabled always; the rect is set per draw. */
static ID3D11RasterizerState *get_rasterizer_state(struct aex_d3d11_backend *bd,
                                                   struct aex_draw_params *p) {
  if (bd->rs_valid_ && bd->rs_orient_ == p->permitted_orientations_) return bd->rs_;
  {
    D3D11_RASTERIZER_DESC rd;
    ID3D11RasterizerState *rs = NULL;
    memset(&rd, 0, sizeof(rd));
    rd.FillMode = D3D11_FILL_SOLID;
    if (p->permitted_orientations_ == RASTERIZER_BOTH) {
      rd.CullMode = D3D11_CULL_NONE;
      rd.FrontCounterClockwise = FALSE;
    } else if (p->permitted_orientations_ & RASTERIZER_CLOCKWISE) {
      rd.CullMode = D3D11_CULL_BACK;
      rd.FrontCounterClockwise = FALSE;
    } else {
      rd.CullMode = D3D11_CULL_BACK;
      rd.FrontCounterClockwise = TRUE;
    }
    rd.DepthClipEnable = TRUE;
    rd.ScissorEnable = TRUE;
    if (FAILED(ID3D11Device_CreateRasterizerState(bd->device_, &rd, &rs))) return NULL;
    if (bd->rs_) ID3D11RasterizerState_Release(bd->rs_);
    bd->rs_ = rs;
    bd->rs_valid_ = 1;
    bd->rs_orient_ = p->permitted_orientations_;
  }
  return bd->rs_;
}

/* Cached blend state, rebuilt only when the blend descriptor changes. */
static ID3D11BlendState *get_blend_state(struct aex_d3d11_backend *bd,
                                         struct aex_draw_params *p) {
  D3D11_BLEND_DESC bd_desc;
  ID3D11BlendState *bs = NULL;
  UINT8 mask = 0;
  memset(&bd_desc, 0, sizeof(bd_desc));
  bd_desc.AlphaToCoverageEnable = FALSE;
  bd_desc.IndependentBlendEnable = FALSE;
  bd_desc.RenderTarget[0].BlendEnable = TRUE;
  bd_desc.RenderTarget[0].SrcBlend = blend_func_d3d(p->src_rgb_fn_);
  bd_desc.RenderTarget[0].DestBlend = blend_func_d3d(p->dst_rgb_fn_);
  bd_desc.RenderTarget[0].BlendOp = blend_eq_d3d(p->rgb_eq_);
  bd_desc.RenderTarget[0].SrcBlendAlpha = blend_func_d3d(p->src_alpha_fn_);
  bd_desc.RenderTarget[0].DestBlendAlpha = blend_func_d3d(p->dst_alpha_fn_);
  bd_desc.RenderTarget[0].BlendOpAlpha = blend_eq_d3d(p->alpha_eq_);
  if (p->enable_red_) mask |= D3D11_COLOR_WRITE_ENABLE_RED;
  if (p->enable_green_) mask |= D3D11_COLOR_WRITE_ENABLE_GREEN;
  if (p->enable_blue_) mask |= D3D11_COLOR_WRITE_ENABLE_BLUE;
  if (p->enable_alpha_) mask |= D3D11_COLOR_WRITE_ENABLE_ALPHA;
  bd_desc.RenderTarget[0].RenderTargetWriteMask = mask;
  if (bd->bs_valid_ && !memcmp(&bd->bs_sig_, &bd_desc, sizeof(bd_desc))) return bd->bs_;
  if (FAILED(ID3D11Device_CreateBlendState(bd->device_, &bd_desc, &bs))) return NULL;
  if (bd->bs_) ID3D11BlendState_Release(bd->bs_);
  bd->bs_ = bs;
  bd->bs_valid_ = 1;
  bd->bs_sig_ = bd_desc;
  return bd->bs_;
}

/* Cached depth-stencil state, rebuilt only when the descriptor changes. */
static ID3D11DepthStencilState *get_depthstencil_state(struct aex_d3d11_backend *bd,
                                                       struct aex_draw_params *p) {
  D3D11_DEPTH_STENCIL_DESC dd;
  ID3D11DepthStencilState *ds = NULL;
  memset(&dd, 0, sizeof(dd));
  dd.DepthEnable = p->enable_zbuf_test_ ? TRUE : FALSE;
  dd.DepthWriteMask = p->enable_zbuf_write_ ? D3D11_DEPTH_WRITE_MASK_ALL : D3D11_DEPTH_WRITE_MASK_ZERO;
  dd.DepthFunc = zbuf_func_d3d(p->zbuf_func_);
  dd.StencilEnable = p->enable_stencil_test_ ? TRUE : FALSE;
  dd.StencilReadMask = 0xFF;
  dd.StencilWriteMask = 0xFF;
  dd.FrontFace.StencilFailOp = stencil_op_d3d(p->stencil_cw_sfail_);
  dd.FrontFace.StencilDepthFailOp = stencil_op_d3d(p->stencil_cw_zfail_);
  dd.FrontFace.StencilPassOp = stencil_op_d3d(p->stencil_cw_zpass_);
  dd.FrontFace.StencilFunc = stencil_func_d3d(p->stencil_cw_func_);
  dd.BackFace.StencilFailOp = stencil_op_d3d(p->stencil_ccw_sfail_);
  dd.BackFace.StencilDepthFailOp = stencil_op_d3d(p->stencil_ccw_zfail_);
  dd.BackFace.StencilPassOp = stencil_op_d3d(p->stencil_ccw_zpass_);
  dd.BackFace.StencilFunc = stencil_func_d3d(p->stencil_ccw_func_);
  if (bd->ds_valid_ && !memcmp(&bd->ds_sig_, &dd, sizeof(dd))) return bd->ds_;
  if (FAILED(ID3D11Device_CreateDepthStencilState(bd->device_, &dd, &ds))) return NULL;
  if (bd->ds_) ID3D11DepthStencilState_Release(bd->ds_);
  bd->ds_ = ds;
  bd->ds_valid_ = 1;
  bd->ds_sig_ = dd;
  return bd->ds_;
}

/* Ensure the persistent vertex buffer is at least `bytes` and upload `data`. */
static int ensure_vb(struct aex_d3d11_backend *bd, UINT bytes, const void *data) {
  if (bytes > bd->vb_capacity_) {
    D3D11_BUFFER_DESC bdesc;
    ID3D11Buffer *vb = NULL;
    memset(&bdesc, 0, sizeof(bdesc));
    bdesc.Usage = D3D11_USAGE_DEFAULT;
    bdesc.ByteWidth = bytes;
    bdesc.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    if (FAILED(ID3D11Device_CreateBuffer(bd->device_, &bdesc, NULL, &vb))) return -1;
    if (bd->vb_) ID3D11Buffer_Release(bd->vb_);
    bd->vb_ = vb;
    bd->vb_capacity_ = bytes;
  }
  ID3D11DeviceContext_UpdateSubresource(bd->context_, (ID3D11Resource *) bd->vb_,
                                        0, NULL, data, 0, 0);
  return 0;
}

/* Ensure the persistent constant buffer is at least `bytes` and upload `data`. */
static int ensure_cb(struct aex_d3d11_backend *bd, UINT bytes, const void *data) {
  if (bytes > bd->cb_capacity_) {
    D3D11_BUFFER_DESC bdesc;
    ID3D11Buffer *cb = NULL;
    memset(&bdesc, 0, sizeof(bdesc));
    bdesc.Usage = D3D11_USAGE_DEFAULT;
    bdesc.ByteWidth = bytes;
    bdesc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    if (FAILED(ID3D11Device_CreateBuffer(bd->device_, &bdesc, NULL, &cb))) return -1;
    if (bd->cb_) ID3D11Buffer_Release(bd->cb_);
    bd->cb_ = cb;
    bd->cb_capacity_ = bytes;
  }
  ID3D11DeviceContext_UpdateSubresource(bd->context_, (ID3D11Resource *) bd->cb_,
                                        0, NULL, data, 0, 0);
  return 0;
}

static D3D11_TEXTURE_ADDRESS_MODE wrap_d3d(enum s2d_wrap w) {
  switch (w) {
    case s2d_clamp_to_edge: return D3D11_TEXTURE_ADDRESS_CLAMP;
    case s2d_repeat: return D3D11_TEXTURE_ADDRESS_WRAP;
    case s2d_mirrored_repeat: return D3D11_TEXTURE_ADDRESS_MIRROR;
    default: return D3D11_TEXTURE_ADDRESS_CLAMP;
  }
}

/* Expand one source pixel (in the sampler's component format) to RGBA8. */
static void expand_pixel_rgba(const uint8_t *s, enum s2d_tex_components comp, uint8_t *out) {
  switch (comp) {
    case s2d_rgba:
      out[0] = s[0]; out[1] = s[1]; out[2] = s[2]; out[3] = s[3];
      break;
    case s2d_rgb:
      out[0] = s[0]; out[1] = s[1]; out[2] = s[2]; out[3] = 255;
      break;
    case s2d_luminance_alpha:
      out[0] = s[0]; out[1] = s[0]; out[2] = s[0]; out[3] = s[1];
      break;
    case s2d_luminance:
      out[0] = s[0]; out[1] = s[0]; out[2] = s[0]; out[3] = 255;
      break;
    case s2d_alpha:
      out[0] = 0; out[1] = 0; out[2] = 0; out[3] = s[0];
      break;
    default:
      out[0] = 0; out[1] = 0; out[2] = 0; out[3] = 255;
      break;
  }
}

/* Upload mipmap level 0 of a sampler_2d into a D3D11 Texture2D (RGBA8) and build
 * a matching SamplerState. GL texture space has its origin bottom-left and D3D
 * top-left, so rows are flipped vertically on upload. Returns 0 on success and
 * fills the SRV and sampler out-params (caller releases); -1 on failure (e.g.
 * incomplete). */
static int upload_sampler_2d(ID3D11Device *device, struct sampler_2d *s2d,
                             ID3D11ShaderResourceView **psrv, ID3D11SamplerState **psamp) {
  struct sampler_2d_map *m;
  D3D11_TEXTURE2D_DESC td;
  D3D11_SUBRESOURCE_DATA init;
  D3D11_SAMPLER_DESC sd;
  ID3D11Texture2D *tex = NULL;
  uint8_t *rgba = NULL;
  int src_bpp;
  int x, y;

  *psrv = NULL;
  *psamp = NULL;
  if (!s2d || !s2d->num_maps_ || !s2d->mipmaps_ || !s2d->mipmaps_[0].bitmap_) return -1;
  m = &s2d->mipmaps_[0];
  if (m->width_ <= 0 || m->height_ <= 0) return -1;

  switch (m->components_) {
    case s2d_rgba: src_bpp = 4; break;
    case s2d_rgb: src_bpp = 3; break;
    case s2d_luminance_alpha: src_bpp = 2; break;
    case s2d_luminance: src_bpp = 1; break;
    case s2d_alpha: src_bpp = 1; break;
    default: return -1;
  }

  rgba = (uint8_t *) malloc((size_t) m->width_ * m->height_ * 4);
  if (!rgba) return -1;
  for (y = 0; y < m->height_; y++) {
    /* Flip vertically: D3D row y = GL row (height-1-y). */
    const uint8_t *src = (const uint8_t *) m->bitmap_ +
                         (size_t) (m->height_ - 1 - y) * m->num_bytes_per_bitmap_row_;
    uint8_t *dst = rgba + (size_t) y * m->width_ * 4;
    for (x = 0; x < m->width_; x++) {
      expand_pixel_rgba(src + (size_t) x * src_bpp, m->components_, dst + (size_t) x * 4);
    }
  }

  memset(&td, 0, sizeof(td));
  td.Width = (UINT) m->width_;
  td.Height = (UINT) m->height_;
  td.MipLevels = 1;
  td.ArraySize = 1;
  td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
  td.SampleDesc.Count = 1;
  td.Usage = D3D11_USAGE_IMMUTABLE;
  td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
  memset(&init, 0, sizeof(init));
  init.pSysMem = rgba;
  init.SysMemPitch = (UINT) m->width_ * 4;
  if (FAILED(ID3D11Device_CreateTexture2D(device, &td, &init, &tex))) {
    free(rgba);
    return -1;
  }
  free(rgba);
  if (FAILED(ID3D11Device_CreateShaderResourceView(device, (ID3D11Resource *) tex, NULL, psrv))) {
    ID3D11Texture2D_Release(tex);
    return -1;
  }
  ID3D11Texture2D_Release(tex);

  memset(&sd, 0, sizeof(sd));
  sd.Filter = (s2d->mag_filter_ == s2d_linear)
                ? D3D11_FILTER_MIN_MAG_MIP_LINEAR
                : D3D11_FILTER_MIN_MAG_MIP_POINT;
  sd.AddressU = wrap_d3d(s2d->wrap_s_);
  sd.AddressV = wrap_d3d(s2d->wrap_t_);
  sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
  sd.MaxLOD = D3D11_FLOAT32_MAX;
  if (FAILED(ID3D11Device_CreateSamplerState(device, &sd, psamp))) {
    ID3D11ShaderResourceView_Release(*psrv);
    *psrv = NULL;
    return -1;
  }
  return 0;
}

/* The general draw path. Renders one draw into params->rgba_ through D3D11 and
 * reads the result back. Returns 1 if it drew, 0 to decline (software renders).
 *
 * This slice handles the shape NanoVG and the tests actually use: triangle lists,
 * colour only (no depth/stencil), and uniforms packed into a single b0 cbuffer
 * in uniform-table location order. It packs the vertex buffer on the CPU by
 * reading the attribute set exactly the way the software rasterizer does
 * (aex_attrib_fetch_component), so the two paths cannot disagree about vertex
 * values. */

/* Map a GLES2 primitive mode to the D3D11 topology that assembles the same
 * primitives from a sequential vertex stream. Indexed draws are unrolled into a
 * per-element vertex buffer, so topology applies to the element sequence. Returns
 * FALSE for modes with no D3D topology (line loop, triangle fan), which the
 * backend declines to software. */
static BOOL mode_to_topology(primitive_assembly_mode_t mode, D3D11_PRIMITIVE_TOPOLOGY *ptopo) {
  switch (mode) {
    case PAM_POINTS: *ptopo = D3D11_PRIMITIVE_TOPOLOGY_POINTLIST; return TRUE;
    case PAM_LINES: *ptopo = D3D11_PRIMITIVE_TOPOLOGY_LINELIST; return TRUE;
    case PAM_LINE_STRIP: *ptopo = D3D11_PRIMITIVE_TOPOLOGY_LINESTRIP; return TRUE;
    case PAM_TRIANGLES: *ptopo = D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST; return TRUE;
    case PAM_TRIANGLE_STRIP: *ptopo = D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP; return TRUE;
    case PAM_LINE_LOOP: /* no D3D equivalent */
    case PAM_TRIANGLE_FAN: /* no D3D equivalent */
    default: return FALSE;
  }
}

/* Build a compiled pipeline for the program identified by params' shaders:
 * translate both stages to HLSL, compile them, and build the input layout. Cached
 * on the backend keyed by the shader pointers. Returns the pipeline (owned by the
 * backend) or NULL to decline (software renders). */
/* Ensure the persistent offscreen target, depth-stencil and staging textures
 * match the requested size, creating (or recreating) them only when the size
 * changes. Returns 0 on success, non-zero on failure. */
static int ensure_target(struct aex_d3d11_backend *bd, unsigned int width, unsigned int height) {
  ID3D11Device *device = bd->device_;
  D3D11_TEXTURE2D_DESC tex_desc;
  HRESULT hr;

  if (bd->target_ && bd->target_width_ == width && bd->target_height_ == height) {
    return 0;
  }
  if (bd->rtv_) { ID3D11RenderTargetView_Release(bd->rtv_); bd->rtv_ = NULL; }
  if (bd->staging_) { ID3D11Texture2D_Release(bd->staging_); bd->staging_ = NULL; }
  if (bd->target_) { ID3D11Texture2D_Release(bd->target_); bd->target_ = NULL; }
  if (bd->dsv_) { ID3D11DepthStencilView_Release(bd->dsv_); bd->dsv_ = NULL; }
  if (bd->dsstaging_) { ID3D11Texture2D_Release(bd->dsstaging_); bd->dsstaging_ = NULL; }
  if (bd->dstex_) { ID3D11Texture2D_Release(bd->dstex_); bd->dstex_ = NULL; }

  memset(&tex_desc, 0, sizeof(tex_desc));
  tex_desc.Width = width;
  tex_desc.Height = height;
  tex_desc.MipLevels = 1;
  tex_desc.ArraySize = 1;
  tex_desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
  tex_desc.SampleDesc.Count = 1;
  tex_desc.Usage = D3D11_USAGE_DEFAULT;
  tex_desc.BindFlags = D3D11_BIND_RENDER_TARGET;
  hr = ID3D11Device_CreateTexture2D(device, &tex_desc, NULL, &bd->target_);
  if (FAILED(hr)) return -1;
  tex_desc.Usage = D3D11_USAGE_STAGING;
  tex_desc.BindFlags = 0;
  tex_desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
  hr = ID3D11Device_CreateTexture2D(device, &tex_desc, NULL, &bd->staging_);
  if (FAILED(hr)) return -1;
  hr = ID3D11Device_CreateRenderTargetView(device, (ID3D11Resource *) bd->target_, NULL, &bd->rtv_);
  if (FAILED(hr)) return -1;

  memset(&tex_desc, 0, sizeof(tex_desc));
  tex_desc.Width = width;
  tex_desc.Height = height;
  tex_desc.MipLevels = 1;
  tex_desc.ArraySize = 1;
  tex_desc.Format = DXGI_FORMAT_D32_FLOAT_S8X24_UINT;
  tex_desc.SampleDesc.Count = 1;
  tex_desc.Usage = D3D11_USAGE_DEFAULT;
  tex_desc.BindFlags = D3D11_BIND_DEPTH_STENCIL;
  hr = ID3D11Device_CreateTexture2D(device, &tex_desc, NULL, &bd->dstex_);
  if (FAILED(hr)) return -1;
  tex_desc.Usage = D3D11_USAGE_STAGING;
  tex_desc.BindFlags = 0;
  tex_desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
  hr = ID3D11Device_CreateTexture2D(device, &tex_desc, NULL, &bd->dsstaging_);
  if (FAILED(hr)) return -1;
  {
    D3D11_DEPTH_STENCIL_VIEW_DESC dsvd;
    memset(&dsvd, 0, sizeof(dsvd));
    dsvd.Format = DXGI_FORMAT_D32_FLOAT_S8X24_UINT;
    dsvd.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D;
    hr = ID3D11Device_CreateDepthStencilView(device, (ID3D11Resource *) bd->dstex_, &dsvd, &bd->dsv_);
    if (FAILED(hr)) return -1;
  }

  bd->target_width_ = width;
  bd->target_height_ = height;
  bd->target_valid_ = 0;
  bd->dirty_ = 0;
  return 0;
}

static struct aex_d3d11_pipeline *get_pipeline(struct aex_d3d11_backend *bd,
                                               struct aex_draw_params *params) {
  ID3D11Device *device = bd->device_;
  struct sl_shader *vs_sh = params->vertex_shader_;
  struct sl_shader *fs_sh = params->fragment_shader_;
  struct primitive_assembly *pa = params->pa_;
  struct aex_d3d11_pipeline *p;
  char *vs_hlsl = NULL, *fs_hlsl = NULL;
  ID3DBlob *vs_blob = NULL, *ps_blob = NULL;
  ID3D11VertexShader *vs = NULL;
  ID3D11PixelShader *ps = NULL;
  ID3D11InputLayout *layout = NULL;
  D3D11_INPUT_ELEMENT_DESC *elems = NULL;
  size_t num_cols = pa->num_cols_;
  size_t u;
  HRESULT hr;

  for (p = bd->pipelines_; p; p = p->next_) {
    if (p->vs_sh_ == vs_sh && p->fs_sh_ == fs_sh) return p;
  }

  if (aex_hlsl_translate_program_shader(vs_sh, 1, params->uniforms_, &vs_hlsl)) goto done;
  if (aex_hlsl_translate_program_shader(fs_sh, 0, params->uniforms_, &fs_hlsl)) goto done;
  vs_blob = d3d11_compile_hlsl(vs_hlsl, "main", "vs_4_0");
  if (!vs_blob) goto done;
  ps_blob = d3d11_compile_hlsl(fs_hlsl, "main", "ps_4_0");
  if (!ps_blob) goto done;
  hr = ID3D11Device_CreateVertexShader(device,
                                       ID3D10Blob_GetBufferPointer(vs_blob),
                                       ID3D10Blob_GetBufferSize(vs_blob),
                                       NULL, &vs);
  if (FAILED(hr)) goto done;
  hr = ID3D11Device_CreatePixelShader(device,
                                      ID3D10Blob_GetBufferPointer(ps_blob),
                                      ID3D10Blob_GetBufferSize(ps_blob),
                                      NULL, &ps);
  if (FAILED(hr)) goto done;

  elems = (D3D11_INPUT_ELEMENT_DESC *) calloc(num_cols ? num_cols : 1,
                                              sizeof(D3D11_INPUT_ELEMENT_DESC));
  if (!elems) goto done;
  {
    size_t nelem = 0;
    u = 0;
    while (u < num_cols) {
      struct primitive_assembly_column_descriptor *cd = pa->column_descriptors_ + u;
      int attr_index = cd->attrib_index_;
      size_t run = 1;
      int order;
      while (u + run < num_cols &&
             pa->column_descriptors_[u + run].attrib_index_ == attr_index) {
        run++;
      }
      (void) attr_index;
      order = attr_decl_order(vs_sh, cd->register_);
      if (order < 0) order = 0;
      elems[nelem].SemanticName = "TEXCOORD";
      elems[nelem].SemanticIndex = (UINT) order;
      switch (run) {
        case 1: elems[nelem].Format = DXGI_FORMAT_R32_FLOAT; break;
        case 2: elems[nelem].Format = DXGI_FORMAT_R32G32_FLOAT; break;
        case 3: elems[nelem].Format = DXGI_FORMAT_R32G32B32_FLOAT; break;
        default: elems[nelem].Format = DXGI_FORMAT_R32G32B32A32_FLOAT; break;
      }
      elems[nelem].InputSlot = 0;
      elems[nelem].AlignedByteOffset = (UINT) (u * sizeof(float));
      elems[nelem].InputSlotClass = D3D11_INPUT_PER_VERTEX_DATA;
      elems[nelem].InstanceDataStepRate = 0;
      nelem++;
      u += run;
    }
    hr = ID3D11Device_CreateInputLayout(device, elems, (UINT) nelem,
                                        ID3D10Blob_GetBufferPointer(vs_blob),
                                        ID3D10Blob_GetBufferSize(vs_blob), &layout);
  }
  if (FAILED(hr)) {
    fprintf(stderr, "d3d11_draw: CreateInputLayout failed: 0x%08lx\n", (unsigned long) hr);
    goto done;
  }

  p = (struct aex_d3d11_pipeline *) calloc(1, sizeof(*p));
  if (!p) goto done;
  p->vs_sh_ = vs_sh;
  p->fs_sh_ = fs_sh;
  p->vs_ = vs;
  p->ps_ = ps;
  p->layout_ = layout;
  p->next_ = bd->pipelines_;
  bd->pipelines_ = p;

done:
  free(vs_hlsl);
  free(fs_hlsl);
  free(elems);
  if (vs_blob) ID3D10Blob_Release(vs_blob);
  if (ps_blob) ID3D10Blob_Release(ps_blob);
  /* On failure p is NULL and the locals are released; on success ownership moved
   * into p, so clear the locals so they are not released below. */
  if (!p) {
    if (layout) ID3D11InputLayout_Release(layout);
    if (ps) ID3D11PixelShader_Release(ps);
    if (vs) ID3D11VertexShader_Release(vs);
  }
  return p;
}

/* Copy the resident target and depth-stencil back into the CPU-side framebuffer
 * buffers recorded by the last draw, so ReadPixels, glClear or a software-path
 * draw see current contents. No-op when nothing has been drawn since the last
 * flush. Returns 1 (buffers current) or 0 on failure. */
static int d3d11_flush(struct aex_backend *backend) {
  struct aex_d3d11_backend *bd = d3d11_data(backend);
  ID3D11DeviceContext *context = bd->context_;
  D3D11_MAPPED_SUBRESOURCE mapped;
  HRESULT hr;
  unsigned int width = bd->rb_width_;
  unsigned int height = bd->rb_height_;

  if (!bd->dirty_) return 1;
  if (!width || !height || !bd->target_ || !bd->staging_) {
    bd->dirty_ = 0;
    return 1;
  }

  /* Color: target (BGRA8) -> staging -> CPU rgba_ (RGBA byte order). */
  ID3D11DeviceContext_CopyResource(context, (ID3D11Resource *) bd->staging_,
                                   (ID3D11Resource *) bd->target_);
  memset(&mapped, 0, sizeof(mapped));
  hr = ID3D11DeviceContext_Map(context, (ID3D11Resource *) bd->staging_, 0,
                               D3D11_MAP_READ, 0, &mapped);
  if (FAILED(hr)) return 0;
  if (bd->rb_rgba_) {
    unsigned int y, x;
    for (y = 0; y < height; y++) {
      const unsigned char *src = (const unsigned char *) mapped.pData + (size_t) y * mapped.RowPitch;
      unsigned char *dst = bd->rb_rgba_ + (size_t) y * bd->rb_rgba_stride_;
      for (x = 0; x < width; x++) {
        dst[x * 4 + 0] = src[x * 4 + 2]; /* R */
        dst[x * 4 + 1] = src[x * 4 + 1]; /* G */
        dst[x * 4 + 2] = src[x * 4 + 0]; /* B */
        dst[x * 4 + 3] = src[x * 4 + 3]; /* A */
      }
    }
  }
  ID3D11DeviceContext_Unmap(context, (ID3D11Resource *) bd->staging_, 0);

  /* Depth-stencil: D32_FLOAT_S8X24 is 8 bytes/px: float depth then stencil in
   * byte 4. The zbuf holds depth as an integer in [0, max_z_]. */
  if ((bd->rb_zbuf_ || bd->rb_stencil_) && bd->dstex_ && bd->dsstaging_) {
    float max_z = (float) (bd->rb_max_z_ ? bd->rb_max_z_ : 0xFFFFFFFFu);
    ID3D11DeviceContext_CopyResource(context, (ID3D11Resource *) bd->dsstaging_,
                                     (ID3D11Resource *) bd->dstex_);
    memset(&mapped, 0, sizeof(mapped));
    hr = ID3D11DeviceContext_Map(context, (ID3D11Resource *) bd->dsstaging_, 0,
                                 D3D11_MAP_READ, 0, &mapped);
    if (FAILED(hr)) return 0;
    {
      unsigned int y, x;
      for (y = 0; y < height; y++) {
        const uint8_t *src = (const uint8_t *) mapped.pData + (size_t) y * mapped.RowPitch;
        for (x = 0; x < width; x++) {
          if (bd->rb_zbuf_ && bd->rb_zbuf_step_) {
            float d;
            uint32_t zv;
            uint8_t *zp = bd->rb_zbuf_ + (size_t) y * bd->rb_zbuf_stride_ +
                          (size_t) x * bd->rb_zbuf_step_;
            memcpy(&d, src + (size_t) x * 8, 4);
            if (d < 0.0f) d = 0.0f;
            if (d > 1.0f) d = 1.0f;
            zv = (uint32_t) (d * max_z + 0.5f);
            if (bd->rb_zbuf_step_ == 2) *(uint16_t *) zp = (uint16_t) zv;
            else *(uint32_t *) zp = zv;
          }
          if (bd->rb_stencil_ && bd->rb_stencil_step_) {
            bd->rb_stencil_[(size_t) y * bd->rb_stencil_stride_ +
                            (size_t) x * bd->rb_stencil_step_] = src[(size_t) x * 8 + 4];
          }
        }
      }
    }
    ID3D11DeviceContext_Unmap(context, (ID3D11Resource *) bd->dsstaging_, 0);
  }

  bd->dirty_ = 0;
  return 1;
}

static int d3d11_draw(struct aex_backend *backend, struct aex_draw_params *params) {
  struct aex_d3d11_backend *bd = d3d11_data(backend);
  ID3D11Device *device;
  ID3D11DeviceContext *context;
  struct sl_shader *vs_sh, *fs_sh;
  struct primitive_assembly *pa;
  struct attrib_set *as;
  struct aex_d3d11_pipeline *pipe;
  float *cb_data = NULL;
  size_t cb_bytes = 0;
  ID3D11RasterizerState *rs = NULL;
  ID3D11BlendState *bs = NULL;
  ID3D11DepthStencilState *ds = NULL;
  ID3D11ShaderResourceView *srvs[16];
  ID3D11SamplerState *samplers[16];
  int num_samplers = 0;
  float *verts = NULL;
  const uint32_t *indices32 = NULL;
  uint32_t *own_indices = NULL;
  size_t num_vertices;
  size_t num_cols;
  size_t stride;
  size_t u;
  D3D11_VIEWPORT vp;
  unsigned int width, height;
  D3D11_PRIMITIVE_TOPOLOGY topology;
  int rc = 0;

  if (!bd) return 0;
  memset(srvs, 0, sizeof(srvs));
  memset(samplers, 0, sizeof(samplers));
  device = bd->device_;
  context = bd->context_;
  vs_sh = params->vertex_shader_;
  fs_sh = params->fragment_shader_;
  pa = params->pa_;
  as = params->as_;

  /* Decline anything this slice does not render correctly; software covers it. */
  if (!vs_sh || !fs_sh || !pa || !as) return 0;
  if (!mode_to_topology(params->mode_, &topology)) return 0;
  if (!params->rgba_) return 0;

  num_cols = pa->num_cols_;
  num_vertices = params->num_elements_;
  if (!num_cols || !num_vertices) return 0;

  /* Index buffer, if indexed. */
  if (params->indices_) {
    /* Expand to uint32 for uniform access. */
    size_t i;
    own_indices = (uint32_t *) malloc(num_vertices * sizeof(uint32_t));
    if (!own_indices) return 0;
    switch (params->index_type_) {
      case PAIT_UNSIGNED_BYTE: {
        const uint8_t *src = (const uint8_t *) params->indices_;
        for (i = 0; i < num_vertices; i++) own_indices[i] = src[i];
        break;
      }
      case PAIT_UNSIGNED_SHORT: {
        const uint16_t *src = (const uint16_t *) params->indices_;
        for (i = 0; i < num_vertices; i++) own_indices[i] = src[i];
        break;
      }
      case PAIT_UNSIGNED_INT: {
        memcpy(own_indices, params->indices_, num_vertices * sizeof(uint32_t));
        break;
      }
      default:
        free(own_indices);
        return 0;
    }
    indices32 = own_indices;
  }

  /* 1-2. Get the compiled pipeline (shaders + input pipe->layout_) for this program.
   *      Cached, so the HLSL translate and D3DCompile happen once per program. */
  pipe = get_pipeline(bd, params);
  if (!pipe) goto done;

  /* 3. Pack the vertex buffer: num_vertices rows, each row is num_cols floats. */
  stride = num_cols * sizeof(float);
  verts = (float *) malloc(num_vertices * stride);
  if (!verts) goto done;
  for (u = 0; u < num_vertices; u++) {
    size_t c;
    for (c = 0; c < num_cols; c++) {
      struct primitive_assembly_column_descriptor *cd = pa->column_descriptors_ + c;
      float val;
      if (cd->attrib_index_ >= 0 && (size_t) cd->attrib_index_ < as->num_attribs_) {
        val = aex_attrib_fetch_component(as->attribs_ + cd->attrib_index_,
                                         cd->attrib_element_index_, u, indices32);
      } else {
        val = 0.0f;
      }
      verts[u * num_cols + c] = val;
    }
  }
  /* 3. Upload the packed vertex data into the persistent vertex buffer. */
  if (ensure_vb(bd, (UINT) (num_vertices * stride), verts)) goto done;

  /* 3b. Upload the program's uniforms into the persistent constant buffer. An
   *     empty table means no cbuffer; a shader with no uniforms does not read
   *     b0, so binding none is fine. */
  cb_data = pack_cbuffer(params->uniforms_, &cb_bytes);
  if (cb_data && cb_bytes) {
    if (ensure_cb(bd, (UINT) cb_bytes, cb_data)) goto done;
  }

  /* 4. Persistent offscreen BGRA8 bd->target_ + depth-stencil + bd->staging_, created once
   *    per size (ensure_target recreates only when the framebuffer size changes). */
  width = params->screen_width_;
  height = params->screen_height_;
  if (!width || !height) goto done;
  if (ensure_target(bd, width, height)) goto done;

  /* 5. Rasterizer, blend and depth-stencil state (cached; rebuilt only when the
   *    draw params that determine them change). The scissor rect itself is set
   *    per draw below. */
  rs = get_rasterizer_state(bd, params);
  if (!rs) goto done;
  ID3D11DeviceContext_RSSetState(context, rs);
  bs = get_blend_state(bd, params);
  if (!bs) goto done;
  ds = get_depthstencil_state(bd, params);
  if (!ds) goto done;

  ID3D11DeviceContext_OMSetRenderTargets(context, 1, &bd->rtv_, bd->dsv_);
  {
    /* Skip the full-resolution seed upload when the resident target already
     * holds the correct logical contents for these CPU-side buffers: a prior
     * draw rendered into it and nothing changed the framebuffer since (the
     * generation is unchanged). Otherwise (first draw, after a clear, after the
     * buffers/size changed, or after a software draw) seed from the CPU buffers,
     * which the context keeps current by flushing before any CPU-side access. */
    int can_skip_seed = bd->target_valid_ &&
                        bd->rb_rgba_ == params->rgba_ &&
                        bd->rb_zbuf_ == params->zbuf_ &&
                        bd->rb_stencil_ == params->stencil_buf_ &&
                        bd->rb_width_ == width &&
                        bd->rb_height_ == height &&
                        bd->target_gen_ == params->framebuffer_generation_;
    if (!can_skip_seed) {
      unsigned int y, x;
      /* Seed the color target from the framebuffer contents so undrawn pixels and
       * blending against prior output match the software path. rgba_ is RGBA byte
       * order; the target is BGRA8, so swizzle on upload. */
      uint8_t *seed = (uint8_t *) malloc((size_t) width * height * 4);
      if (!seed) goto done;
      for (y = 0; y < height; y++) {
        const unsigned char *src = params->rgba_ + (size_t) y * params->rgba_stride_;
        unsigned char *dst = seed + (size_t) y * width * 4;
        for (x = 0; x < width; x++) {
          dst[x * 4 + 0] = src[x * 4 + 2]; /* B */
          dst[x * 4 + 1] = src[x * 4 + 1]; /* G */
          dst[x * 4 + 2] = src[x * 4 + 0]; /* R */
          dst[x * 4 + 3] = src[x * 4 + 3]; /* A */
        }
      }
      ID3D11DeviceContext_UpdateSubresource(context, (ID3D11Resource *) bd->target_, 0,
                                            NULL, seed, (UINT) width * 4, 0);
      free(seed);
      {
        /* Seed depth-stencil from zbuf/stencil. D32_FLOAT_S8X24 is 8 bytes/px:
         * 32-bit float depth, then the 8-bit stencil in byte 4. The zbuf holds
         * depth as an integer in [0, max_z_]; D3D wants [0,1]. With no depth or
         * stencil attachment, depth starts at 1.0 and stencil at 0. */
        uint8_t *dsseed = (uint8_t *) malloc((size_t) width * height * 8);
        float max_z = (float) (params->max_z_ ? params->max_z_ : 0xFFFFFFFFu);
        if (!dsseed) goto done;
        for (y = 0; y < height; y++) {
          uint8_t *dst = dsseed + (size_t) y * width * 8;
          for (x = 0; x < width; x++) {
            float d = 1.0f;
            uint8_t s = 0;
            if (params->zbuf_ && params->zbuf_step_) {
              const uint8_t *zp = params->zbuf_ + (size_t) y * params->zbuf_stride_ +
                                  (size_t) x * params->zbuf_step_;
              uint32_t zv = (params->zbuf_step_ == 2) ? *(const uint16_t *) zp
                                                      : *(const uint32_t *) zp;
              d = (float) zv / max_z;
            }
            if (params->stencil_buf_ && params->stencil_step_) {
              s = params->stencil_buf_[(size_t) y * params->stencil_stride_ +
                                       (size_t) x * params->stencil_step_];
            }
            memcpy(dst + (size_t) x * 8, &d, 4);
            dst[(size_t) x * 8 + 4] = s;
            dst[(size_t) x * 8 + 5] = dst[(size_t) x * 8 + 6] = dst[(size_t) x * 8 + 7] = 0;
          }
        }
        ID3D11DeviceContext_UpdateSubresource(context, (ID3D11Resource *) bd->dstex_, 0,
                                              NULL, dsseed, (UINT) width * 8, 0);
        free(dsseed);
      }
    }
  }
  memset(&vp, 0, sizeof(vp));
  vp.TopLeftX = (float) params->vp_x_;
  vp.TopLeftY = (float) ((int) height - params->vp_y_ - params->vp_height_);
  vp.Width = (float) params->vp_width_;
  vp.Height = (float) params->vp_height_;
  vp.MinDepth = 0.0f;
  vp.MaxDepth = 1.0f;
  ID3D11DeviceContext_RSSetViewports(context, 1, &vp);

  /* Scissor rect: GL gives it bottom-origin; D3D wants top-origin. Clamp to the
   * bd->target_ so the rect is always valid. */
  {
    D3D11_RECT sr;
    int top = (int) height - (params->scissor_bottom_counted_from_bottom_ + params->scissor_height_);
    int left = params->scissor_left_;
    int right = left + params->scissor_width_;
    int bottom = top + params->scissor_height_;
    if (left < 0) left = 0;
    if (top < 0) top = 0;
    if (right > (int) width) right = (int) width;
    if (bottom > (int) height) bottom = (int) height;
    if (right < left) right = left;
    if (bottom < top) bottom = top;
    sr.left = left;
    sr.top = top;
    sr.right = right;
    sr.bottom = bottom;
    ID3D11DeviceContext_RSSetScissorRects(context, 1, &sr);
  }

  /* Bind blend state and the constant blend factor (used by BF_CONSTANT_*). */
  {
    float bfactor[4];
    bfactor[0] = params->constant_red_ / 255.0f;
    bfactor[1] = params->constant_grn_ / 255.0f;
    bfactor[2] = params->constant_blu_ / 255.0f;
    bfactor[3] = params->constant_alpha_ / 255.0f;
    ID3D11DeviceContext_OMSetBlendState(context, bs, bfactor, 0xFFFFFFFF);
    ID3D11DeviceContext_OMSetDepthStencilState(context, ds, 0);
  }

  /* 6. Draw. */
  {
    UINT vs_stride = (UINT) stride;
    UINT offset = 0;
    ID3D11DeviceContext_IASetInputLayout(context, pipe->layout_);
    ID3D11DeviceContext_IASetVertexBuffers(context, 0, 1, &bd->vb_, &vs_stride, &offset);
    ID3D11DeviceContext_IASetPrimitiveTopology(context, topology);
    ID3D11DeviceContext_VSSetShader(context, pipe->vs_, NULL, 0);
    ID3D11DeviceContext_PSSetShader(context, pipe->ps_, NULL, 0);
    if (bd->cb_) {
      ID3D11DeviceContext_VSSetConstantBuffers(context, 0, 1, &bd->cb_);
      ID3D11DeviceContext_PSSetConstantBuffers(context, 0, 1, &bd->cb_);
    }
    /* Bind samplers in uniform-table location order, matching the emitter's
     * t<n>/s<n> assignment. Each sampler uniform's texture unit is the integer
     * glUniform1i wrote into its slab; sampler_2d_units_[unit] is the image. */
    if (params->uniforms_ && params->sampler_2d_units_) {
      size_t num_locations = 0;
      size_t loc;
      if (sl_uniform_table_num_locations(params->uniforms_, &num_locations)) goto done;
      for (loc = 0; loc < num_locations && num_samplers < 16; loc++) {
        void *slab = NULL;
        sl_reg_alloc_kind_t kind = slrak_void;
        size_t name_length = 0;
        char namebuf[256];
        uint32_t unit;
        struct sampler_2d *s2d;
        if (sl_uniform_get_location_info(params->uniforms_, loc, &slab, &kind,
                                         &name_length, namebuf, NULL, NULL)) goto done;
        if (kind != slrak_sampler2D) continue;
        if (!slab) goto done;
        unit = *(uint32_t *) slab;
        if (unit >= params->num_sampler_2d_units_) goto done;
        s2d = (struct sampler_2d *) params->sampler_2d_units_[unit];
        if (upload_sampler_2d(device, s2d, &srvs[num_samplers], &samplers[num_samplers])) {
          rc = 0;
          goto done;
        }
        num_samplers++;
      }
      if (num_samplers) {
        ID3D11DeviceContext_PSSetShaderResources(context, 0, (UINT) num_samplers, srvs);
        ID3D11DeviceContext_PSSetSamplers(context, 0, (UINT) num_samplers, samplers);
        ID3D11DeviceContext_VSSetShaderResources(context, 0, (UINT) num_samplers, srvs);
        ID3D11DeviceContext_VSSetSamplers(context, 0, (UINT) num_samplers, samplers);
      }
    }
    ID3D11DeviceContext_Draw(context, (UINT) num_vertices, 0);
  }

  /* 7. Defer the readback. The target now holds the result; mark it dirty so a
   *    later flush copies it back into the CPU buffers. Remember which buffers to
   *    copy into (from this draw's params) for that flush. */
  bd->target_valid_ = 1;
  bd->target_gen_ = params->framebuffer_generation_;
  bd->dirty_ = 1;
  bd->rb_rgba_ = params->rgba_;
  bd->rb_rgba_stride_ = params->rgba_stride_;
  bd->rb_zbuf_ = params->zbuf_;
  bd->rb_zbuf_stride_ = params->zbuf_stride_;
  bd->rb_zbuf_step_ = params->zbuf_step_;
  bd->rb_stencil_ = params->stencil_buf_;
  bd->rb_stencil_stride_ = params->stencil_stride_;
  bd->rb_stencil_step_ = params->stencil_step_;
  bd->rb_max_z_ = params->max_z_;
  bd->rb_width_ = width;
  bd->rb_height_ = height;
  rc = 1;

done:
  free(verts);
  free(own_indices);
  free(cb_data);
  /* The pipeline's shaders/layout, the vertex/constant buffers, the rasterizer/
   * blend/depth-stencil states and the target/depth textures are all persistent
   * and owned by the backend, so they are not released here. */
  {
    int si;
    for (si = 0; si < num_samplers; si++) {
      if (srvs[si]) ID3D11ShaderResourceView_Release(srvs[si]);
      if (samplers[si]) ID3D11SamplerState_Release(samplers[si]);
    }
  }
  return rc;
}

struct aex_backend *aex_d3d11_backend_create(void) {
  UINT flags = 0;
  D3D_FEATURE_LEVEL feature_levels[] = { D3D_FEATURE_LEVEL_11_0,
                                         D3D_FEATURE_LEVEL_10_1,
                                         D3D_FEATURE_LEVEL_10_0 };
  D3D_FEATURE_LEVEL obtained;
  ID3D11Device *device = NULL;
  ID3D11DeviceContext *context = NULL;
  HRESULT hr;
  struct aex_d3d11_backend *b;
  struct aex_backend *backend;
  int driver_type = D3D_DRIVER_TYPE_HARDWARE;

  hr = D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, flags,
                         feature_levels,
                         sizeof(feature_levels) / sizeof(feature_levels[0]),
                         D3D11_SDK_VERSION, &device, &obtained, &context);
  if (FAILED(hr)) {
    /* Fall back to WARP (software rasterizer device) so a machine without a
     * usable hardware driver, or Wine configured that way, still gets a device.
     * The hardware->WARP order mirrors what a robust backend should try. */
    driver_type = D3D_DRIVER_TYPE_WARP;
    hr = D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_WARP, NULL, flags,
                           feature_levels,
                           sizeof(feature_levels) / sizeof(feature_levels[0]),
                           D3D11_SDK_VERSION, &device, &obtained, &context);
    if (FAILED(hr)) {
      return NULL;
    }
  }

  b = (struct aex_d3d11_backend *) calloc(1, sizeof(*b));
  if (!b) {
    ID3D11DeviceContext_Release(context);
    ID3D11Device_Release(device);
    return NULL;
  }
  b->device_ = device;
  b->context_ = context;
  b->driver_type_ = (int) driver_type;
  b->feature_level_ = (int) obtained;

  backend = (struct aex_backend *) calloc(1, sizeof(*backend));
  if (!backend) {
    ID3D11DeviceContext_Release(context);
    ID3D11Device_Release(device);
    free(b);
    return NULL;
  }
  backend->data_ = b;
  backend->draw_ = d3d11_draw;
  backend->flush_ = d3d11_flush;

  return backend;
}

int aex_d3d11_backend_describe(struct aex_backend *backend,
                               char *adapter_name, size_t adapter_name_size,
                               int *pdriver, int *pfeature_level) {
  struct aex_d3d11_backend *bd;
  IDXGIDevice *dxgi_device = NULL;
  IDXGIAdapter *adapter = NULL;
  DXGI_ADAPTER_DESC desc;
  int ok = 0;

  if (!backend) return 0;
  bd = d3d11_data(backend);
  if (!bd || !bd->device_) return 0;

  if (adapter_name && adapter_name_size) adapter_name[0] = 0;
  if (pdriver) *pdriver = bd->driver_type_;
  if (pfeature_level) *pfeature_level = bd->feature_level_;

  /* The adapter description tells us whether this is a real GPU or a software
   * adapter (e.g. llvmpipe via vkd3d, or WARP). */
  if (SUCCEEDED(ID3D11Device_QueryInterface(bd->device_, &IID_IDXGIDevice,
                                            (void **) &dxgi_device))) {
    if (SUCCEEDED(IDXGIDevice_GetAdapter(dxgi_device, &adapter))) {
      memset(&desc, 0, sizeof(desc));
      if (SUCCEEDED(IDXGIAdapter_GetDesc(adapter, &desc))) {
        if (adapter_name && adapter_name_size) {
          /* desc.Description is a wide string; keep the ASCII subset. */
          size_t i;
          for (i = 0; i + 1 < adapter_name_size && desc.Description[i]; i++) {
            wchar_t wc = desc.Description[i];
            adapter_name[i] = (wc < 128) ? (char) wc : '?';
          }
          adapter_name[i] = 0;
        }
        ok = 1;
      }
      IDXGIAdapter_Release(adapter);
    }
    IDXGIDevice_Release(dxgi_device);
  }
  return ok;
}

void aex_d3d11_backend_destroy(struct aex_backend *backend) {
  struct aex_d3d11_backend *b;

  if (!backend) {
    return;
  }
  b = d3d11_data(backend);
  if (b) {
    struct aex_d3d11_pipeline *p = b->pipelines_;
    while (p) {
      struct aex_d3d11_pipeline *next = p->next_;
      if (p->layout_) ID3D11InputLayout_Release(p->layout_);
      if (p->ps_) ID3D11PixelShader_Release(p->ps_);
      if (p->vs_) ID3D11VertexShader_Release(p->vs_);
      free(p);
      p = next;
    }
    if (b->rtv_) ID3D11RenderTargetView_Release(b->rtv_);
    if (b->staging_) ID3D11Texture2D_Release(b->staging_);
    if (b->target_) ID3D11Texture2D_Release(b->target_);
    if (b->dsv_) ID3D11DepthStencilView_Release(b->dsv_);
    if (b->dsstaging_) ID3D11Texture2D_Release(b->dsstaging_);
    if (b->dstex_) ID3D11Texture2D_Release(b->dstex_);
    if (b->vb_) ID3D11Buffer_Release(b->vb_);
    if (b->cb_) ID3D11Buffer_Release(b->cb_);
    if (b->rs_) ID3D11RasterizerState_Release(b->rs_);
    if (b->bs_) ID3D11BlendState_Release(b->bs_);
    if (b->ds_) ID3D11DepthStencilState_Release(b->ds_);
    if (b->context_) {
      ID3D11DeviceContext_Release(b->context_);
    }
    if (b->device_) {
      ID3D11Device_Release(b->device_);
    }
    free(b);
  }
  free(backend);
}

int aex_d3d11_backend_probe_clear(struct aex_backend *backend,
                                  unsigned int width, unsigned int height,
                                  unsigned char r, unsigned char g,
                                  unsigned char b, unsigned char a) {
  struct aex_d3d11_backend *bd;
  ID3D11Device *device;
  ID3D11DeviceContext *context;
  D3D11_TEXTURE2D_DESC tex_desc;
  ID3D11Texture2D *target = NULL;
  ID3D11Texture2D *staging = NULL;
  ID3D11RenderTargetView *rtv = NULL;
  D3D11_MAPPED_SUBRESOURCE mapped;
  float clear_color[4];
  int rc = 1;
  HRESULT hr;

  if (!backend || !(bd = d3d11_data(backend))) {
    return 1;
  }
  device = bd->device_;
  context = bd->context_;

  /* Offscreen render target: BGRA8, usable as a render target and copy source. */
  memset(&tex_desc, 0, sizeof(tex_desc));
  tex_desc.Width = width;
  tex_desc.Height = height;
  tex_desc.MipLevels = 1;
  tex_desc.ArraySize = 1;
  tex_desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
  tex_desc.SampleDesc.Count = 1;
  tex_desc.Usage = D3D11_USAGE_DEFAULT;
  tex_desc.BindFlags = D3D11_BIND_RENDER_TARGET;
  hr = ID3D11Device_CreateTexture2D(device, &tex_desc, NULL, &target);
  if (FAILED(hr)) {
    fprintf(stderr, "probe: CreateTexture2D(target) failed: 0x%08lx\n", (unsigned long) hr);
    goto done;
  }

  /* Matching staging texture to read the result back to the CPU. */
  tex_desc.Usage = D3D11_USAGE_STAGING;
  tex_desc.BindFlags = 0;
  tex_desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
  hr = ID3D11Device_CreateTexture2D(device, &tex_desc, NULL, &staging);
  if (FAILED(hr)) {
    fprintf(stderr, "probe: CreateTexture2D(staging) failed: 0x%08lx\n", (unsigned long) hr);
    goto done;
  }

  hr = ID3D11Device_CreateRenderTargetView(device, (ID3D11Resource *) target, NULL, &rtv);
  if (FAILED(hr)) {
    fprintf(stderr, "probe: CreateRenderTargetView failed: 0x%08lx\n", (unsigned long) hr);
    goto done;
  }

  /* Clear in normalized [0,1] units. */
  clear_color[0] = r / 255.0f;
  clear_color[1] = g / 255.0f;
  clear_color[2] = b / 255.0f;
  clear_color[3] = a / 255.0f;
  ID3D11DeviceContext_OMSetRenderTargets(context, 1, &rtv, NULL);
  ID3D11DeviceContext_ClearRenderTargetView(context, rtv, clear_color);

  /* GPU -> staging, then map and read the first pixel. */
  ID3D11DeviceContext_CopyResource(context, (ID3D11Resource *) staging, (ID3D11Resource *) target);
  memset(&mapped, 0, sizeof(mapped));
  hr = ID3D11DeviceContext_Map(context, (ID3D11Resource *) staging, 0, D3D11_MAP_READ, 0, &mapped);
  if (FAILED(hr)) {
    fprintf(stderr, "probe: Map(staging) failed: 0x%08lx\n", (unsigned long) hr);
    goto done;
  }

  {
    /* BGRA order in memory. Compare against the requested components. */
    const unsigned char *px = (const unsigned char *) mapped.pData;
    unsigned char got_b = px[0], got_g = px[1], got_r = px[2], got_a = px[3];
    if (got_r != r || got_g != g || got_b != b || got_a != a) {
      fprintf(stderr, "probe: pixel mismatch: got %u %u %u %u, want %u %u %u %u\n",
              got_r, got_g, got_b, got_a, r, g, b, a);
      goto done;
    }
  }
  ID3D11DeviceContext_Unmap(context, (ID3D11Resource *) staging, 0);
  rc = 0;

done:
  if (rtv) {
    ID3D11RenderTargetView_Release(rtv);
  }
  if (staging) {
    ID3D11Texture2D_Release(staging);
  }
  if (target) {
    ID3D11Texture2D_Release(target);
  }
  return rc;
}

/* Compile HLSL source with D3DCompile. Returns an ID3DBlob (caller releases) or
 * NULL; on failure the compiler's message goes to stderr. */
static ID3DBlob *d3d11_compile_hlsl(const char *hlsl, const char *entry,
                                    const char *profile) {
  ID3DBlob *code = NULL;
  ID3DBlob *errs = NULL;
  HRESULT hr;

  hr = D3DCompile(hlsl, strlen(hlsl), "aex.hlsl", NULL, NULL,
                  entry, profile, 0, 0, &code, &errs);
  if (FAILED(hr)) {
    if (errs) {
      fprintf(stderr, "D3DCompile(%s) failed: %.*s\n", profile,
              (int) ID3D10Blob_GetBufferSize(errs),
              (const char *) ID3D10Blob_GetBufferPointer(errs));
      ID3D10Blob_Release(errs);
    } else {
      fprintf(stderr, "D3DCompile(%s) failed: 0x%08lx\n", profile,
              (unsigned long) hr);
    }
    if (code) ID3D10Blob_Release(code);
    return NULL;
  }
  if (errs) ID3D10Blob_Release(errs);
  return code;
}

int aex_d3d11_backend_probe_triangle(struct aex_backend *backend,
                                     unsigned int width, unsigned int height,
                                     const float positions[6],
                                     unsigned char r, unsigned char g,
                                     unsigned char b, unsigned char a,
                                     unsigned char *rgba_out) {
  /* The GLSL the probe renders through. The vertex shader takes one vec2
   * attribute and writes gl_Position; the fragment shader writes a uniform
   * color. This is the NanoVG shader shape reduced to one attribute, one
   * uniform and no varyings, so the probe proves the pipeline (translate,
   * compile, input layout, vertex buffer, draw, readback) rather than the
   * binding machinery. */
  static const char *vertex_glsl =
    "#version 100\n"
    "attribute vec2 aPos;\n"
    "void main()\n"
    "{\n"
    "   gl_Position = vec4( aPos, 0.0, 1.0);\n"
    "}\n";
  static const char *fragment_glsl =
    "#version 100\n"
    "precision mediump float;\n"
    "uniform vec4 uColor;\n"
    "void main()\n"
    "{\n"
    "   gl_FragColor = uColor;\n"
    "}\n";

  struct aex_d3d11_backend *bd;
  ID3D11Device *device;
  ID3D11DeviceContext *context;
  char *vs_hlsl = NULL;
  char *fs_hlsl = NULL;
  ID3DBlob *vs_blob = NULL;
  ID3DBlob *ps_blob = NULL;
  ID3D11VertexShader *vs = NULL;
  ID3D11PixelShader *ps = NULL;
  ID3D11InputLayout *layout = NULL;
  ID3D11Buffer *vb = NULL;
  ID3D11Buffer *cb = NULL;
  ID3D11Texture2D *target = NULL;
  ID3D11Texture2D *staging = NULL;
  ID3D11RenderTargetView *rtv = NULL;
  ID3D11RasterizerState *rs = NULL;
  D3D11_INPUT_ELEMENT_DESC elem;
  D3D11_BUFFER_DESC bd_desc;
  D3D11_SUBRESOURCE_DATA init;
  D3D11_TEXTURE2D_DESC tex_desc;
  D3D11_VIEWPORT vp;
  D3D11_MAPPED_SUBRESOURCE mapped;
  float color[4];
  float verts[6];
  int rc = 1;
  HRESULT hr;
  int i;

  if (!backend || !(bd = d3d11_data(backend)) || !rgba_out || !positions) {
    return 1;
  }
  device = bd->device_;
  context = bd->context_;

  /* 1. GLSL -> HLSL -> shader blobs. */
  if (aex_hlsl_translate(vertex_glsl, 1, &vs_hlsl)) {
    fprintf(stderr, "probe_triangle: translate(vertex) failed\n");
    goto done;
  }
  if (aex_hlsl_translate(fragment_glsl, 0, &fs_hlsl)) {
    fprintf(stderr, "probe_triangle: translate(fragment) failed\n");
    goto done;
  }
  vs_blob = d3d11_compile_hlsl(vs_hlsl, "main", "vs_4_0");
  if (!vs_blob) goto done;
  ps_blob = d3d11_compile_hlsl(fs_hlsl, "main", "ps_4_0");
  if (!ps_blob) goto done;

  hr = ID3D11Device_CreateVertexShader(device,
                                       ID3D10Blob_GetBufferPointer(vs_blob),
                                       ID3D10Blob_GetBufferSize(vs_blob),
                                       NULL, &vs);
  if (FAILED(hr)) {
    fprintf(stderr, "probe_triangle: CreateVertexShader failed: 0x%08lx\n", (unsigned long) hr);
    goto done;
  }
  hr = ID3D11Device_CreatePixelShader(device,
                                      ID3D10Blob_GetBufferPointer(ps_blob),
                                      ID3D10Blob_GetBufferSize(ps_blob),
                                      NULL, &ps);
  if (FAILED(hr)) {
    fprintf(stderr, "probe_triangle: CreatePixelShader failed: 0x%08lx\n", (unsigned long) hr);
    goto done;
  }

  /* 2. Input layout: one float2 attribute at slot 0, semantic ATTR0 (the
   *    semantic the emitter gives the first attribute). */
  memset(&elem, 0, sizeof(elem));
  elem.SemanticName = "TEXCOORD";
  elem.SemanticIndex = 0;
  elem.Format = DXGI_FORMAT_R32G32_FLOAT;
  elem.InputSlot = 0;
  elem.AlignedByteOffset = 0;
  elem.InputSlotClass = D3D11_INPUT_PER_VERTEX_DATA;
  elem.InstanceDataStepRate = 0;
  hr = ID3D11Device_CreateInputLayout(device, &elem, 1,
                                      ID3D10Blob_GetBufferPointer(vs_blob),
                                      ID3D10Blob_GetBufferSize(vs_blob),
                                      &layout);
  if (FAILED(hr)) {
    fprintf(stderr, "probe_triangle: CreateInputLayout failed: 0x%08lx\n", (unsigned long) hr);
    goto done;
  }

  /* 3. Vertex buffer with the three positions. */
  for (i = 0; i < 6; i++) verts[i] = positions[i];
  memset(&bd_desc, 0, sizeof(bd_desc));
  bd_desc.Usage = D3D11_USAGE_IMMUTABLE;
  bd_desc.ByteWidth = sizeof(verts);
  bd_desc.BindFlags = D3D11_BIND_VERTEX_BUFFER;
  memset(&init, 0, sizeof(init));
  init.pSysMem = verts;
  hr = ID3D11Device_CreateBuffer(device, &bd_desc, &init, &vb);
  if (FAILED(hr)) {
    fprintf(stderr, "probe_triangle: CreateBuffer(vb) failed: 0x%08lx\n", (unsigned long) hr);
    goto done;
  }

  /* 4. Constant buffer for the uColor uniform (one float4). The emitted HLSL
   *    puts uniforms in cbuffer AexGlobals : register(b0). */
  color[0] = r / 255.0f;
  color[1] = g / 255.0f;
  color[2] = b / 255.0f;
  color[3] = a / 255.0f;
  memset(&bd_desc, 0, sizeof(bd_desc));
  bd_desc.Usage = D3D11_USAGE_DYNAMIC;
  bd_desc.ByteWidth = 16; /* one float4, D3D11 cbuffers are 16-byte aligned */
  bd_desc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
  bd_desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
  hr = ID3D11Device_CreateBuffer(device, &bd_desc, NULL, &cb);
  if (FAILED(hr)) {
    fprintf(stderr, "probe_triangle: CreateBuffer(cb) failed: 0x%08lx\n", (unsigned long) hr);
    goto done;
  }

  /* 5. Offscreen BGRA8 render target + staging for readback. */
  memset(&tex_desc, 0, sizeof(tex_desc));
  tex_desc.Width = width;
  tex_desc.Height = height;
  tex_desc.MipLevels = 1;
  tex_desc.ArraySize = 1;
  tex_desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
  tex_desc.SampleDesc.Count = 1;
  tex_desc.Usage = D3D11_USAGE_DEFAULT;
  tex_desc.BindFlags = D3D11_BIND_RENDER_TARGET;
  hr = ID3D11Device_CreateTexture2D(device, &tex_desc, NULL, &target);
  if (FAILED(hr)) {
    fprintf(stderr, "probe_triangle: CreateTexture2D(target) failed: 0x%08lx\n", (unsigned long) hr);
    goto done;
  }
  tex_desc.Usage = D3D11_USAGE_STAGING;
  tex_desc.BindFlags = 0;
  tex_desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
  hr = ID3D11Device_CreateTexture2D(device, &tex_desc, NULL, &staging);
  if (FAILED(hr)) {
    fprintf(stderr, "probe_triangle: CreateTexture2D(staging) failed: 0x%08lx\n", (unsigned long) hr);
    goto done;
  }
  hr = ID3D11Device_CreateRenderTargetView(device, (ID3D11Resource *) target, NULL, &rtv);
  if (FAILED(hr)) {
    fprintf(stderr, "probe_triangle: CreateRenderTargetView failed: 0x%08lx\n", (unsigned long) hr);
    goto done;
  }

  /* 6. Bind state and draw. */
  {
    /* Disable culling explicitly: the default rasterizer state culls back faces,
     * and NDC handedness through the viewport transform makes the winding easy to
     * get wrong for a probe. GLES2's default is also no culling. */
    D3D11_RASTERIZER_DESC rd;
    memset(&rd, 0, sizeof(rd));
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;
    rd.FrontCounterClockwise = FALSE;
    rd.DepthClipEnable = TRUE;
    hr = ID3D11Device_CreateRasterizerState(device, &rd, &rs);
    if (FAILED(hr)) {
      fprintf(stderr, "probe_triangle: CreateRasterizerState failed: 0x%08lx\n", (unsigned long) hr);
      goto done;
    }
    ID3D11DeviceContext_RSSetState(context, rs);
  }
  ID3D11DeviceContext_OMSetRenderTargets(context, 1, &rtv, NULL);
  {
    float clear[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
    ID3D11DeviceContext_ClearRenderTargetView(context, rtv, clear);
  }
  memset(&vp, 0, sizeof(vp));
  vp.TopLeftX = 0.0f;
  vp.TopLeftY = 0.0f;
  vp.Width = (float) width;
  vp.Height = (float) height;
  vp.MinDepth = 0.0f;
  vp.MaxDepth = 1.0f;
  ID3D11DeviceContext_RSSetViewports(context, 1, &vp);

  /* Upload the color into the constant buffer. */
  memset(&mapped, 0, sizeof(mapped));
  hr = ID3D11DeviceContext_Map(context, (ID3D11Resource *) cb, 0,
                               D3D11_MAP_WRITE_DISCARD, 0, &mapped);
  if (FAILED(hr)) {
    fprintf(stderr, "probe_triangle: Map(cb) failed: 0x%08lx\n", (unsigned long) hr);
    goto done;
  }
  memcpy(mapped.pData, color, sizeof(color));
  ID3D11DeviceContext_Unmap(context, (ID3D11Resource *) cb, 0);

  {
    UINT stride = sizeof(float) * 2;
    UINT offset = 0;
    ID3D11DeviceContext_IASetInputLayout(context, layout);
    ID3D11DeviceContext_IASetVertexBuffers(context, 0, 1, &vb, &stride, &offset);
    ID3D11DeviceContext_IASetPrimitiveTopology(context, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_VSSetShader(context, vs, NULL, 0);
    ID3D11DeviceContext_VSSetConstantBuffers(context, 0, 1, &cb);
    ID3D11DeviceContext_PSSetShader(context, ps, NULL, 0);
    ID3D11DeviceContext_PSSetConstantBuffers(context, 0, 1, &cb);
    ID3D11DeviceContext_Draw(context, 3, 0);
  }

  /* 7. Read back the target. */
  ID3D11DeviceContext_CopyResource(context, (ID3D11Resource *) staging,
                                   (ID3D11Resource *) target);
  memset(&mapped, 0, sizeof(mapped));
  hr = ID3D11DeviceContext_Map(context, (ID3D11Resource *) staging, 0,
                               D3D11_MAP_READ, 0, &mapped);
  if (FAILED(hr)) {
    fprintf(stderr, "probe_triangle: Map(staging) failed: 0x%08lx\n", (unsigned long) hr);
    goto done;
  }
  {
    /* Target is BGRA8; convert each pixel to R,G,B,A byte order. */
    unsigned int y, x;
    for (y = 0; y < height; y++) {
      const unsigned char *src = (const unsigned char *) mapped.pData + (size_t) y * mapped.RowPitch;
      unsigned char *dst = rgba_out + (size_t) y * width * 4;
      for (x = 0; x < width; x++) {
        dst[x * 4 + 0] = src[x * 4 + 2]; /* R */
        dst[x * 4 + 1] = src[x * 4 + 1]; /* G */
        dst[x * 4 + 2] = src[x * 4 + 0]; /* B */
        dst[x * 4 + 3] = src[x * 4 + 3]; /* A */
      }
    }
  }
  ID3D11DeviceContext_Unmap(context, (ID3D11Resource *) staging, 0);
  rc = 0;

done:
  free(vs_hlsl);
  free(fs_hlsl);
  if (cb) ID3D11Buffer_Release(cb);
  if (vb) ID3D11Buffer_Release(vb);
  if (layout) ID3D11InputLayout_Release(layout);
  if (ps) ID3D11PixelShader_Release(ps);
  if (vs) ID3D11VertexShader_Release(vs);
  if (rtv) ID3D11RenderTargetView_Release(rtv);
  if (rs) ID3D11RasterizerState_Release(rs);
  if (staging) ID3D11Texture2D_Release(staging);
  if (target) ID3D11Texture2D_Release(target);
  if (ps_blob) ID3D10Blob_Release(ps_blob);
  if (vs_blob) ID3D10Blob_Release(vs_blob);
  return rc;
}

#else /* not Windows */

struct aex_backend *aex_d3d11_backend_create(void) {
  return NULL;
}

void aex_d3d11_backend_destroy(struct aex_backend *backend) {
  (void) backend;
}

int aex_d3d11_backend_describe(struct aex_backend *backend,
                               char *adapter_name, size_t adapter_name_size,
                               int *pdriver, int *pfeature_level) {
  (void) backend;
  (void) adapter_name;
  (void) adapter_name_size;
  (void) pdriver;
  (void) pfeature_level;
  return 0;
}

int aex_d3d11_backend_probe_clear(struct aex_backend *backend,
                                  unsigned int width, unsigned int height,
                                  unsigned char r, unsigned char g,
                                  unsigned char b, unsigned char a) {
  (void) backend;
  (void) width;
  (void) height;
  (void) r;
  (void) g;
  (void) b;
  (void) a;
  return 1;
}

int aex_d3d11_backend_probe_triangle(struct aex_backend *backend,
                                     unsigned int width, unsigned int height,
                                     const float positions[6],
                                     unsigned char r, unsigned char g,
                                     unsigned char b, unsigned char a,
                                     unsigned char *rgba_out) {
  (void) backend;
  (void) width;
  (void) height;
  (void) positions;
  (void) r;
  (void) g;
  (void) b;
  (void) a;
  (void) rgba_out;
  return 1;
}

#endif /* _WIN32 / __CYGWIN__ */
