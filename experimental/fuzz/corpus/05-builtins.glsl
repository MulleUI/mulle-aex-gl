// Every scalar/vector type, constructors, swizzles and builtins in one pair.
precision highp float;
attribute vec4 a_position;
uniform mat4 u_matrix;
uniform vec3 u_translate;
varying vec2 v_uv;
varying vec4 v_mix;
void main()
{
   vec4 p = u_matrix * a_position;
   p.xy += u_translate.xy;
   float a = radians( 45.0);
   float b = degrees( a);
   b = sin( b) * cos( b) + tan( b);
   b = pow( abs( b), 2.0);
   v_mix = vec4( clamp( b, 0.0, 1.0), mix( 0.0, 1.0, 0.5),
                 step( 0.5, b), sign( b));
   v_uv = ( p.xy + 1.0) * 0.5;
   gl_Position = p;
}
precision mediump float;
varying vec2 v_uv;
varying vec4 v_mix;
uniform sampler2D u_albedo;
uniform vec4 u_tint;
void main()
{
   vec4 t = texture2D( u_albedo, v_uv);
   vec3 r = reflect( normalize( t.rgb), vec3( 0.0, 0.0, 1.0));
   float d = distance( v_uv, vec2( 0.5));
   float l = length( r) + dot( r, t.rgb);
   gl_FragColor = vec4( mix( t.rgb, r, d), v_mix.a * u_tint.a);
}
