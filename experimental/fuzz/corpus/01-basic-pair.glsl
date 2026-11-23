// A basic transform + texture pair. Valid on both sides, so the seed starts the
// fuzzer from a program that actually links.
attribute vec4 a_position;
attribute vec2 a_texcoord;
uniform mat4 u_mvp;
varying vec2 v_texcoord;
void main()
{
   v_texcoord = a_texcoord;
   gl_Position = u_mvp * a_position;
}
precision mediump float;
varying vec2 v_texcoord;
uniform sampler2D u_texture;
void main()
{
   gl_FragColor = texture2D( u_texture, v_texcoord);
}
