// Loops, conditionals and a user-defined function on both sides.
#define TRANSFORM 1
attribute highp vec4 a_position;
attribute highp vec3 a_normal;
uniform highp mat4 u_modelview;
uniform highp mat3 u_normal_matrix;
varying highp vec3 v_normal;
varying highp vec4 v_color;
vec4 shade( vec3 n)
{
   vec4 c = vec4( 0.0, 0.0, 0.0, 1.0);
   for( int i = 0; i < 4; ++i)
   {
      if( n.x > float( i))
         c += vec4( 0.1, 0.2, 0.3, 0.0);
      else
         c -= vec4( 0.01);
   }
   return c;
}
void main()
{
   v_normal = normalize( u_normal_matrix * a_normal);
   v_color = shade( v_normal);
   gl_Position = u_modelview * a_position;
}
precision mediump float;
varying vec3 v_normal;
varying vec4 v_color;
uniform samplerCube u_env;
void main()
{
   vec4 base = v_color;
   for( int i = 0; i < 3; ++i)
   {
      base += textureCube( u_env, v_normal);
   }
   gl_FragColor = base;
}
