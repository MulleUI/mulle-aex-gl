// Arrays, structs, and a function prototype followed by its definition.
struct Light
{
   vec4  position;
   vec4  color;
};
uniform Light u_lights[ 4];
uniform int u_light_count;
attribute vec4 a_position;
attribute vec4 a_color;
varying vec4 v_color;
varying vec3 v_light;
vec3 accumulate( Light l);
vec3 accumulate( Light l)
{
   vec3 d = normalize( l.position.xyz);
   return d * l.color.rgb;
}
void main()
{
   vec3 acc = vec3( 0.0);
   for( int i = 0; i < u_light_count; ++i)
      acc += accumulate( u_lights[ i]);
   v_light = acc;
   v_color = a_color;
   gl_Position = a_position;
}
precision mediump float;
struct Light
{
   vec4  position;
   vec4  color;
};
uniform Light u_lights[ 4];
varying vec4 v_color;
varying vec3 v_light;
void main()
{
   vec4 c = v_color;
   c.rgb += v_light;
   gl_FragColor = clamp( c, 0.0, 1.0);
}
