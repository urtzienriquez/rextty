

// ---------------------------------------------------------------------------
// shaders: Ghostty's (src/renderer/shaders/glsl), trimmed to what we use

#define COMMON                                                                                                         \
    "#version 430 core\n"                                                                                              \
    "layout(binding = 1, std140) uniform Globals {\n"                                                                  \
    "  uniform mat4 projection_matrix;\n"                                                                              \
    "  uniform vec2 screen_size;\n"                                                                                    \
    "  uniform vec2 cell_size;\n"                                                                                      \
    "  uniform uint grid_size_packed_2u16;\n"                                                                          \
    "  uniform vec4 grid_padding;\n"                                                                                   \
    "  uniform uint padding_extend;\n"                                                                                 \
    "  uniform float min_contrast;\n"                                                                                  \
    "  uniform uint cursor_pos_packed_2u16;\n"                                                                         \
    "  uniform uint cursor_color_packed_4u8;\n"                                                                        \
    "  uniform uint bg_color_packed_4u8;\n"                                                                            \
    "  uniform uint bools;\n"                                                                                          \
    "};\n"                                                                                                             \
    "const uint CURSOR_WIDE = 1u;\n"                                                                                   \
    "const uint USE_LINEAR_BLENDING = 4u;\n"                                                                           \
    "const uint USE_LINEAR_CORRECTION = 8u;\n"                                                                         \
    "uvec4 unpack4u8(uint v) { return uvec4(v & 0xFFu, (v >> 8) & 0xFFu, (v >> 16) & 0xFFu, (v >> 24) & 0xFFu); }\n"   \
    "uvec2 unpack2u16(uint v) { return uvec2(v & 0xFFFFu, (v >> 16) & 0xFFFFu); }\n"                                   \
    "float luminance(vec3 c) { return dot(c, vec3(0.2126, 0.7152, 0.0722)); }\n"                                       \
    "vec4 linearize(vec4 srgb) {\n"                                                                                    \
    "  bvec3 cutoff = lessThanEqual(srgb.rgb, vec3(0.04045));\n"                                                       \
    "  vec3 higher = pow((srgb.rgb + vec3(0.055)) / vec3(1.055), vec3(2.4));\n"                                        \
    "  vec3 lower = srgb.rgb / vec3(12.92);\n"                                                                         \
    "  return vec4(mix(higher, lower, cutoff), srgb.a);\n"                                                             \
    "}\n"                                                                                                              \
    "float linearize(float v) { return v <= 0.04045 ? v / 12.92 : pow((v + 0.055) / 1.055, 2.4); }\n"                  \
    "vec4 unlinearize(vec4 lin) {\n"                                                                                   \
    "  bvec3 cutoff = lessThanEqual(lin.rgb, vec3(0.0031308));\n"                                                      \
    "  vec3 higher = pow(lin.rgb, vec3(1.0 / 2.4)) * vec3(1.055) - vec3(0.055);\n"                                     \
    "  vec3 lower = lin.rgb * vec3(12.92);\n"                                                                          \
    "  return vec4(mix(higher, lower, cutoff), lin.a);\n"                                                              \
    "}\n"                                                                                                              \
    "float unlinearize(float v) { return v <= 0.0031308 ? v * 12.92 : pow(v, 1.0 / 2.4) * 1.055 - 0.055; }\n"          \
    "vec4 load_color(uvec4 c, bool linear) {\n"                                                                        \
    "  vec4 color = vec4(c) / vec4(255.0);\n"                                                                          \
    "  if (linear) color = linearize(color);\n"                                                                        \
    "  color.rgb *= color.a;\n"                                                                                        \
    "  return color;\n"                                                                                                \
    "}\n"

static const char *gl_bg_vertex_source = "#version 430 core\n"
                                         "void main() {\n" // one triangle covering the screen
                                         "  vec4 p = vec4(-1.0, -1.0, 1.0, 1.0);\n"
                                         "  if (gl_VertexID == 1) p.x = 3.0;\n"
                                         "  if (gl_VertexID == 2) p.y = 3.0;\n"
                                         "  gl_Position = p;\n"
                                         "}\n";

static const char *gl_bg_fragment_source =
    COMMON "layout(origin_upper_left) in vec4 gl_FragCoord;\n"
           "layout(location = 0) out vec4 out_FragColor;\n"
           "layout(binding = 1, std430) readonly buffer bg_cells { uint cells[]; };\n"
           "void main() {\n"
           "  uvec2 grid_size = unpack2u16(grid_size_packed_2u16);\n"
           "  ivec2 p = ivec2(floor((gl_FragCoord.xy - grid_padding.wx) / cell_size));\n"
           "  p = clamp(p, ivec2(0), ivec2(grid_size) - ivec2(1));\n" // (the padding takes the edge cells' color)
           "  out_FragColor = load_color(unpack4u8(cells[p.y * int(grid_size.x) + p.x]), true);\n"
           "}\n";

static const char *gl_text_vertex_source =
    COMMON "layout(location = 0) in uvec2 glyph_pos;\n"
           "layout(location = 1) in uvec2 glyph_size;\n"
           "layout(location = 2) in ivec2 bearings;\n"
           "layout(location = 3) in uvec2 grid_pos;\n"
           "layout(location = 4) in uvec4 color;\n"
           "layout(location = 5) in uint atlas;\n"
           "layout(location = 6) in uint glyph_bools;\n"
           "const uint IS_CURSOR_GLYPH = 2u;\n"
           "out CellTextVertexOut { flat uint atlas; flat vec4 color; flat vec4 bg_color; vec2 tex_coord; } out_data;\n"
           "layout(binding = 1, std430) readonly buffer bg_cells { uint bg_colors[]; };\n"
           "void main() {\n"
           "  uvec2 grid_size = unpack2u16(grid_size_packed_2u16);\n"
           "  uvec2 cursor_pos = unpack2u16(cursor_pos_packed_2u16);\n"
           "  bool cursor_wide = (bools & CURSOR_WIDE) != 0u;\n"
           "  vec2 cell_pos = cell_size * vec2(grid_pos);\n"
           "  int vid = gl_VertexID;\n"
           "  vec2 corner = vec2(float(vid == 1 || vid == 3), float(vid == 2 || vid == 3));\n"
           "  out_data.atlas = atlas;\n"
           "  vec2 size = vec2(glyph_size);\n"
           "  vec2 offset = vec2(bearings);\n"
           "  offset.y = cell_size.y - offset.y;\n"
           "  cell_pos = cell_pos + size * corner + offset;\n"
           "  gl_Position = projection_matrix * vec4(cell_pos.x, cell_pos.y, 0.0, 1.0);\n"
           "  out_data.tex_coord = vec2(glyph_pos) + vec2(glyph_size) * corner;\n"
           "  out_data.color = load_color(color, true);\n"
           "  out_data.bg_color = load_color(unpack4u8(bg_colors[grid_pos.y * grid_size.x + grid_pos.x]), true);\n"
           "  bool at_cursor = ((grid_pos.x == cursor_pos.x) || (cursor_wide && grid_pos.x == cursor_pos.x + 1u))\n"
           "                   && grid_pos.y == cursor_pos.y;\n"
           "  if ((glyph_bools & IS_CURSOR_GLYPH) == 0u && at_cursor)\n"
           "    out_data.color = load_color(unpack4u8(cursor_color_packed_4u8), true);\n"
           "}\n";

static const char *gl_text_fragment_source =
    COMMON "layout(binding = 0) uniform sampler2DRect atlas_grayscale;\n"
           "layout(binding = 1) uniform sampler2DRect atlas_color;\n"
           "in CellTextVertexOut { flat uint atlas; flat vec4 color; flat vec4 bg_color; vec2 tex_coord; } in_data;\n"
           "layout(location = 0) out vec4 out_FragColor;\n"
           "void main() {\n"
           "  bool use_linear_correction = (bools & USE_LINEAR_CORRECTION) != 0u;\n"
           "  if (in_data.atlas == 1u) {\n"
           "    vec4 color = texture(atlas_color, in_data.tex_coord);\n"
           "    if (color.a > 0.0) { color.rgb /= color.a; color = linearize(color); color.rgb *= color.a; }\n"
           "    out_FragColor = color;\n"
           "    return;\n"
           "  }\n"
           "  vec4 color = in_data.color;\n"
           "  float a = texture(atlas_grayscale, in_data.tex_coord).r;\n"
           "  if (use_linear_correction) {\n" // weight the coverage so text looks as heavy as with gamma blending
           "    vec4 bg = in_data.bg_color;\n"
           "    float fg_l = luminance(color.rgb);\n"
           "    float bg_l = luminance(bg.rgb);\n"
           "    if (abs(fg_l - bg_l) > 0.001) {\n"
           "      float blend_l = linearize(unlinearize(fg_l) * a + unlinearize(bg_l) * (1.0 - a));\n"
           "      a = clamp((blend_l - bg_l) / (fg_l - bg_l), 0.0, 1.0);\n"
           "    }\n"
           "  }\n"
           "  out_FragColor = color * a;\n"
           "}\n";

// ---------------------------------------------------------------------------

typedef struct
{ // std140, as the shaders declare it
    f32 proj[16];
    f32 screen[2];
    f32 cell[2];
    u32 grid;
    u32 pad0[3];
    f32 padding[4]; // top, right, bottom, left
    u32 extend;
    f32 min_contrast;
    u32 cursor_pos;
    u32 cursor_color;
    u32 bg_color;
    u32 bools;
    u32 pad1[2];
} ShaderGlobals;

// images: a textured quad (Ghostty's image shader, simplified). The texture is
// sRGB, so sampling gives linear light, like everything drawn into the target.
static const char *gl_image_vertex_source =
    COMMON "layout(location = 0) uniform vec4 dest;\n" // x, y, w, h in grid pixels
           "layout(location = 1) uniform vec4 src;\n"  // the same, in the texture
           "layout(location = 2) uniform vec2 tex_size;\n"
           "out vec2 uv;\n"
           "void main() {\n"
           "  vec2 c = vec2(float(gl_VertexID & 1), float(gl_VertexID >> 1));\n"
           "  gl_Position = projection_matrix * vec4(dest.xy + c * dest.zw, 0.0, 1.0);\n"
           "  uv = (src.xy + c * src.zw) / tex_size;\n"
           "}\n";

static const char *gl_image_fragment_source = "#version 430 core\n"
                                              "in vec2 uv;\n"
                                              "layout(binding = 2) uniform sampler2D image;\n"
                                              "out vec4 color;\n"
                                              "void main() {\n"
                                              "  vec4 c = texture(image, uv);\n"
                                              "  color = vec4(c.rgb * c.a, c.a);\n"
                                              "}\n";

static struct
{
    GLuint img_prog;
    GLuint bg_prog, text_prog;
    GLuint empty_vao, text_vao;
    GLuint text_vbo, bg_ssbo, ubo;
    GLuint tex[2];
    s32 tex_size[2];
    GLuint fbo, fbo_tex;
    s32 fbo_w, fbo_h;
    u64 text_cap, bg_cap;
} gl_state;

static GLuint gl_compile_shader(GLenum type, const char *src)
{
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, NULL);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok)
    {
        char log[1024] = "";
        glGetShaderInfoLog(s, sizeof log, NULL, log);
        fail("shader: %s", log);
        glDeleteShader(s);
        return 0;
    }
    return s;
}

static GLuint gl_program(const char *vs, const char *fs)
{
    GLuint v = gl_compile_shader(GL_VERTEX_SHADER, vs);
    if (!v)
    {
        return 0;
    }
    GLuint f = gl_compile_shader(GL_FRAGMENT_SHADER, fs);
    if (!f)
    {
        glDeleteShader(v);
        return 0;
    }
    GLuint p = glCreateProgram();
    glAttachShader(p, v);
    glAttachShader(p, f);
    glLinkProgram(p);
    glDeleteShader(v);
    glDeleteShader(f);
    GLint ok = 0;
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok)
    {
        char log[1024] = "";
        glGetProgramInfoLog(p, sizeof log, NULL, log);
        fail("link: %s", log);
        glDeleteProgram(p);
        return 0;
    }
    return p;
}

static s32 gl_init(void)
{
    if (epoxy_gl_version() < 43)
    {
        fail("needs OpenGL 4.3 (have %d.%d)", epoxy_gl_version() / 10, epoxy_gl_version() % 10);
        return -1;
    }
    gl_state.bg_prog = gl_program(gl_bg_vertex_source, gl_bg_fragment_source);
    if (!gl_state.bg_prog)
    {
        return -1;
    }
    gl_state.text_prog = gl_program(gl_text_vertex_source, gl_text_fragment_source);
    if (!gl_state.text_prog)
    {
        return -1;
    }
    gl_state.img_prog = gl_program(gl_image_vertex_source, gl_image_fragment_source);
    if (!gl_state.img_prog)
    {
        return -1;
    }
    glGenVertexArrays(1, &gl_state.empty_vao);
    glGenVertexArrays(1, &gl_state.text_vao);
    glGenBuffers(1, &gl_state.text_vbo);
    glGenBuffers(1, &gl_state.bg_ssbo);
    glGenBuffers(1, &gl_state.ubo);
    glBindVertexArray(gl_state.text_vao);
    glBindBuffer(GL_ARRAY_BUFFER, gl_state.text_vbo);
    GLsizei st = sizeof(CellText);
    glVertexAttribIPointer(0, 2, GL_UNSIGNED_SHORT, st, (void *)offsetof(CellText, glyph_x));
    glVertexAttribIPointer(1, 2, GL_UNSIGNED_SHORT, st, (void *)offsetof(CellText, glyph_w));
    glVertexAttribIPointer(2, 2, GL_SHORT, st, (void *)offsetof(CellText, left));
    glVertexAttribIPointer(3, 2, GL_UNSIGNED_SHORT, st, (void *)offsetof(CellText, col));
    glVertexAttribIPointer(4, 4, GL_UNSIGNED_BYTE, st, (void *)offsetof(CellText, color));
    glVertexAttribIPointer(5, 1, GL_UNSIGNED_BYTE, st, (void *)offsetof(CellText, atlas));
    glVertexAttribIPointer(6, 1, GL_UNSIGNED_BYTE, st, (void *)offsetof(CellText, flags));
    for (GLuint i = 0; i < 7; i++)
    {
        glEnableVertexAttribArray(i);
        glVertexAttribDivisor(i, 1);
    }
    glBindVertexArray(0);
    glGenTextures(2, gl_state.tex);
    for (s32 i = 0; i < 2; i++)
    {
        glBindTexture(GL_TEXTURE_RECTANGLE, gl_state.tex[i]);
        glTexParameteri(GL_TEXTURE_RECTANGLE, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_RECTANGLE, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_RECTANGLE, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_RECTANGLE, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    }
    return 0;
}

static void gl_free(void)
{
    if (gl_state.bg_prog)
    {
        glDeleteProgram(gl_state.bg_prog);
    }
    if (gl_state.text_prog)
    {
        glDeleteProgram(gl_state.text_prog);
    }
    if (gl_state.img_prog)
    {
        glDeleteProgram(gl_state.img_prog);
    }
    if (gl_state.empty_vao)
    {
        glDeleteVertexArrays(1, &gl_state.empty_vao);
    }
    if (gl_state.text_vao)
    {
        glDeleteVertexArrays(1, &gl_state.text_vao);
    }
    GLuint bufs[3] = {gl_state.text_vbo, gl_state.bg_ssbo, gl_state.ubo};
    glDeleteBuffers(3, bufs);
    glDeleteTextures(2, gl_state.tex);
    if (gl_state.fbo)
    {
        glDeleteFramebuffers(1, &gl_state.fbo);
    }
    if (gl_state.fbo_tex)
    {
        glDeleteTextures(1, &gl_state.fbo_tex);
    }
    memset(&gl_state, 0, sizeof gl_state);
}

static void gl_upload_atlas(s32 which)
{
    Atlas *a = font_atlas(which);
    if (!a->dirty && gl_state.tex_size[which] == a->size)
    {
        return;
    }
    glBindTexture(GL_TEXTURE_RECTANGLE, gl_state.tex[which]);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    GLenum fmt = which == ATLAS_GRAY ? GL_RED : GL_RGBA;
    if (a->grew || gl_state.tex_size[which] != a->size)
    {
        glTexImage2D(GL_TEXTURE_RECTANGLE, 0, which == ATLAS_GRAY ? GL_R8 : GL_RGBA8, a->size, a->size, 0, fmt,
                     GL_UNSIGNED_BYTE, a->data);
        gl_state.tex_size[which] = a->size;
    }
    else
    { // only the shelves used so far
        s32 h = MIN(a->size, a->y + a->row_h + 1);
        glTexSubImage2D(GL_TEXTURE_RECTANGLE, 0, 0, 0, a->size, h, fmt, GL_UNSIGNED_BYTE, a->data);
    }
    a->dirty = a->grew = false;
}

// the sRGB target we draw into (so blending happens in linear light)
static void gl_ensure_fbo(s32 w, s32 h)
{
    if (gl_state.fbo && gl_state.fbo_w == w && gl_state.fbo_h == h)
    {
        return;
    }
    if (!gl_state.fbo)
    {
        glGenFramebuffers(1, &gl_state.fbo);
    }
    if (gl_state.fbo_tex)
    {
        glDeleteTextures(1, &gl_state.fbo_tex);
    }
    glGenTextures(1, &gl_state.fbo_tex);
    glBindTexture(GL_TEXTURE_2D, gl_state.fbo_tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_SRGB8_ALPHA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glBindFramebuffer(GL_FRAMEBUFFER, gl_state.fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, gl_state.fbo_tex, 0);
    gl_state.fbo_w = w;
    gl_state.fbo_h = h;
}

static void gl_grow_buffer(GLenum target, GLuint buf, u64 *cap, u64 need, const void *data)
{
    glBindBuffer(target, buf);
    if (need > *cap)
    {
        *cap = need + need / 2;
        glBufferData(target, (GLsizeiptr)*cap, NULL, GL_STREAM_DRAW);
    }
    if (need)
    {
        glBufferSubData(target, 0, (GLsizeiptr)need, data);
    }
}

static u32 gl_image_texture(const u8 *rgba, s32 w, s32 h)
{
    GLuint t = 0;
    glGenTextures(1, &t);
    if (!t)
    {
        return 0;
    }
    glBindTexture(GL_TEXTURE_2D, t);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_SRGB8_ALPHA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    return t;
}

static void gl_image_delete(u32 tex)
{
    GLuint t = tex;
    if (t)
    {
        glDeleteTextures(1, &t);
    }
}

static void gl_draw_images(const Frame *f, bool above)
{
    bool any = false;
    for (s32 i = 0; i < f->image_count; i++)
    {
        const GlImage *m = &f->images[i];
        if (m->above_text != above || m->clip_w <= 0 || m->clip_h <= 0)
        {
            continue;
        }
        if (!any)
        {
            any = true;
            glEnable(GL_BLEND);
            glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
            glEnable(GL_SCISSOR_TEST);
            glUseProgram(gl_state.img_prog);
            glBindVertexArray(gl_state.empty_vao);
            glActiveTexture(GL_TEXTURE2);
        }
        // (the scissor counts from the bottom-left of the drawable)
        glScissor(f->pad_left + m->clip_x, f->height - (f->pad_top + m->clip_y + m->clip_h), m->clip_w, m->clip_h);
        glBindTexture(GL_TEXTURE_2D, m->tex);
        glUniform4f(0, (f32)m->x, (f32)m->y, (f32)m->w, (f32)m->h);
        glUniform4f(1, m->sx, m->sy, m->sw, m->sh);
        glUniform2f(2, (f32)m->tex_w, (f32)m->tex_h);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    }
    if (any)
    {
        glDisable(GL_SCISSOR_TEST);
        glDisable(GL_BLEND);
        glActiveTexture(GL_TEXTURE0);
    }
}

static void gl_draw(const Frame *f)
{
    if (f->width <= 0 || f->height <= 0 || f->cols <= 0 || f->rows <= 0)
    {
        return;
    }
    GLint target = 0;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &target);
    gl_ensure_fbo(f->width, f->height);
    gl_upload_atlas(ATLAS_GRAY);
    gl_upload_atlas(ATLAS_COLOR);

    ShaderGlobals g = {0};
    // pixels (with the grid's top-left at 0,0) -> clip space
    f32 l = (f32)-f->pad_left, r = (f32)(f->width - f->pad_left);
    f32 t = (f32)-f->pad_top, b = (f32)(f->height - f->pad_top);
    g.proj[0] = 2 / (r - l);
    g.proj[5] = 2 / (t - b);
    g.proj[10] = -1;
    g.proj[12] = -(r + l) / (r - l);
    g.proj[13] = -(t + b) / (t - b);
    g.proj[15] = 1;
    g.screen[0] = (f32)f->width, g.screen[1] = (f32)f->height;
    g.cell[0] = (f32)f->cell_w, g.cell[1] = (f32)f->cell_h;
    g.grid = (u32)f->cols | (u32)f->rows << 16;
    g.padding[0] = (f32)f->pad_top;
    g.padding[3] = (f32)f->pad_left;
    g.extend = 15;
    g.min_contrast = 1;
    g.cursor_pos = f->cursor_col < 0 ? 0xFFFFFFFFu : ((u32)f->cursor_col | (u32)f->cursor_row << 16);
    g.cursor_color = f->cursor_text;
    g.bg_color = f->default_bg;
    g.bools = (f->cursor_wide ? 1u : 0u) | 4u | 8u; // linear blending, with correction
    glBindBuffer(GL_UNIFORM_BUFFER, gl_state.ubo);
    glBufferData(GL_UNIFORM_BUFFER, sizeof g, &g, GL_STREAM_DRAW);
    glBindBufferBase(GL_UNIFORM_BUFFER, 1, gl_state.ubo);
    gl_grow_buffer(GL_SHADER_STORAGE_BUFFER, gl_state.bg_ssbo, &gl_state.bg_cap, (u64)f->cols * (u64)f->rows * 4,
                   f->bg);
    glBindBufferBase(GL_SHADER_STORAGE_BUFFER, 1, gl_state.bg_ssbo);

    glBindFramebuffer(GL_FRAMEBUFFER, gl_state.fbo);
    glViewport(0, 0, f->width, f->height);
    glEnable(GL_FRAMEBUFFER_SRGB);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    glUseProgram(gl_state.bg_prog);
    glBindVertexArray(gl_state.empty_vao);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    gl_draw_images(f, false);

    if (f->text_count > 0)
    {
        gl_grow_buffer(GL_ARRAY_BUFFER, gl_state.text_vbo, &gl_state.text_cap, (u64)f->text_count * sizeof(CellText),
                       f->text);
        glEnable(GL_BLEND);
        glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA); // (premultiplied)
        glUseProgram(gl_state.text_prog);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_RECTANGLE, gl_state.tex[ATLAS_GRAY]);
        glActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_RECTANGLE, gl_state.tex[ATLAS_COLOR]);
        glBindVertexArray(gl_state.text_vao);
        glDrawArraysInstanced(GL_TRIANGLE_STRIP, 0, 4, f->text_count);
        glDisable(GL_BLEND);
    }
    gl_draw_images(f, true);
    glBindVertexArray(0);
    glDisable(GL_FRAMEBUFFER_SRGB);

    // copy to the widget's framebuffer as is (the bytes are already sRGB)
    glBindFramebuffer(GL_READ_FRAMEBUFFER, gl_state.fbo);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, (GLuint)target);
    glBlitFramebuffer(0, 0, f->width, f->height, 0, 0, f->width, f->height, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)target);
}
