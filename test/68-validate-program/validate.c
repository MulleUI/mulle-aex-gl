/* Copyright (c) 2026 Nat! - Mulle kybernetiK.
 * All rights reserved.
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

/* glValidateProgram and the "XXX" error cases around it.
 *
 * glValidateProgram used to be a no-op: GL_VALIDATE_STATUS left the caller's
 * output variable untouched (so the client read uninitialised memory), and a
 * program that failed to link validated just as silently as one that linked.
 * This test pins the behaviour the API is supposed to have:
 *
 *   - a freshly linked program is not validated yet;
 *   - ValidateProgram on a linked program reports TRUE;
 *   - relinking clears the validation;
 *   - an unknown program name is INVALID_VALUE;
 *   - a program that never linked reports FALSE and gets an info log;
 *   - a program whose link failed reports FALSE and does not set an error.
 *
 * It also covers the neighbouring error cases in the same cluster:
 * ShaderBinary (no binary formats -> every format is unsupported ->
 * INVALID_ENUM, negative count -> INVALID_VALUE) and LineWidth (zero or
 * negative -> INVALID_VALUE, positive is stored and reported back by
 * GL_LINE_WIDTH).
 *
 * This runs on the software path only; no GPU backend is installed.
 */

#include <mulle-aex-gl/gl_es2_impl.h>

#include <stdio.h>


static int   check( int condition, const char *message)
{
   if( condition)
      return( 0);

   fprintf( stderr, "FAILED: %s\n", message);
   return( 1);
}


static int   expect_error( gl_es2_enum expected, const char *message)
{
   gl_es2_enum   error;

   error = aex_gl_es2_GetError();
   if( error == expected)
      return( 0);

   fprintf( stderr, "FAILED: %s: got 0x%04x, expected 0x%04x\n",
            message, (unsigned int) error, (unsigned int) expected);
   return( 1);
}


static gl_es2_uint   compile_shader( gl_es2_enum type, const char *source)
{
   gl_es2_char   log[ 512];
   gl_es2_int    status;
   gl_es2_sizei  length;
   gl_es2_uint   shader;

   shader = aex_gl_es2_CreateShader( type);
   aex_gl_es2_ShaderSource( shader, 1, &source, NULL);
   aex_gl_es2_CompileShader( shader);
   aex_gl_es2_GetShaderiv( shader, GL_ES2_COMPILE_STATUS, &status);
   if( status)
      return( shader);

   aex_gl_es2_GetShaderInfoLog( shader, sizeof( log), &length, log);
   log[ length < sizeof( log) ? length : sizeof( log) - 1] = 0;
   fprintf( stderr, "shader compile failed: %s\n", log);
   return( 0);
}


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
   gl_es2_uint   vertex;
   gl_es2_uint   fragment;
   gl_es2_uint   program;
   gl_es2_uint   never_linked;
   gl_es2_uint   broken;
   gl_es2_int    status;
   gl_es2_float  width;
   gl_es2_char   log[ 128];
   gl_es2_sizei  length;
   int   failed;

   aex_gl_es2_context_init( 32, 0, 0, 8, 8);

   vertex = compile_shader( GL_ES2_VERTEX_SHADER, vertex_source);
   fragment = compile_shader( GL_ES2_FRAGMENT_SHADER, fragment_source);
   if( ! vertex || ! fragment)
      return( 1);

   program = aex_gl_es2_CreateProgram();
   aex_gl_es2_AttachShader( program, vertex);
   aex_gl_es2_AttachShader( program, fragment);
   aex_gl_es2_LinkProgram( program);
   failed = expect_error( GL_ES2_NO_ERROR, "link");

   /* A freshly linked program has not been validated yet. The query must write
    * the result even when it is FALSE; seed the variable with garbage so a
    * missing write would be caught. */
   status = 0x7fffffff;
   aex_gl_es2_GetProgramiv( program, GL_ES2_VALIDATE_STATUS, &status);
   failed |= check( status == GL_ES2_FALSE, "VALIDATE_STATUS is FALSE after link");

   aex_gl_es2_ValidateProgram( program);
   failed |= expect_error( GL_ES2_NO_ERROR, "ValidateProgram( linked)");
   status = 0x7fffffff;
   aex_gl_es2_GetProgramiv( program, GL_ES2_VALIDATE_STATUS, &status);
   failed |= check( status == GL_ES2_TRUE, "VALIDATE_STATUS is TRUE after ValidateProgram");

   /* Relinking invalidates the previous validation, like GL_LINK_STATUS. */
   aex_gl_es2_LinkProgram( program);
   failed |= expect_error( GL_ES2_NO_ERROR, "relink");
   status = 0x7fffffff;
   aex_gl_es2_GetProgramiv( program, GL_ES2_VALIDATE_STATUS, &status);
   failed |= check( status == GL_ES2_FALSE, "relink clears VALIDATE_STATUS");

   /* An unknown name is INVALID_VALUE. */
   aex_gl_es2_ValidateProgram( 0x7fff);
   failed |= expect_error( GL_ES2_INVALID_VALUE, "ValidateProgram( unknown)");

   /* A program that was never linked validates FALSE and says why in its log. */
   never_linked = aex_gl_es2_CreateProgram();
   aex_gl_es2_ValidateProgram( never_linked);
   failed |= expect_error( GL_ES2_NO_ERROR, "ValidateProgram( never linked)");
   status = 0x7fffffff;
   aex_gl_es2_GetProgramiv( never_linked, GL_ES2_VALIDATE_STATUS, &status);
   failed |= check( status == GL_ES2_FALSE, "never-linked program is not validated");
   length = 0;
   aex_gl_es2_GetProgramInfoLog( never_linked, sizeof( log), &length, log);
   failed |= check( length > 0, "never-linked program gets an info log");

   /* A program whose link failed also validates FALSE, but without an error. */
   broken = aex_gl_es2_CreateProgram();
   aex_gl_es2_AttachShader( broken, vertex);
   aex_gl_es2_LinkProgram( broken);
   failed |= expect_error( GL_ES2_NO_ERROR, "link( fragment-less)");
   aex_gl_es2_ValidateProgram( broken);
   failed |= expect_error( GL_ES2_NO_ERROR, "ValidateProgram( broken)");
   status = 0x7fffffff;
   aex_gl_es2_GetProgramiv( broken, GL_ES2_VALIDATE_STATUS, &status);
   failed |= check( status == GL_ES2_FALSE, "failed link does not validate");

   /* No shader binary formats: binaryformat 0 is as unsupported as any other, so
    * the error is INVALID_ENUM; a negative count is INVALID_VALUE. (dEQP expects
    * INVALID_ENUM for an unsupported format, and Mesa llvmpipe returns
    * INVALID_ENUM for format 0 and INVALID_VALUE for a negative count.) */
   aex_gl_es2_ShaderBinary( 0, NULL, 0, NULL, 0);
   failed |= expect_error( GL_ES2_INVALID_ENUM, "ShaderBinary without formats");
   aex_gl_es2_ShaderBinary( -1, NULL, 0, NULL, 0);
   failed |= expect_error( GL_ES2_INVALID_VALUE, "ShaderBinary with negative count");

   /* LineWidth rejects zero and negative widths and stores a positive one. */
   aex_gl_es2_LineWidth( 0.0f);
   failed |= expect_error( GL_ES2_INVALID_VALUE, "LineWidth( 0)");
   aex_gl_es2_LineWidth( -2.0f);
   failed |= expect_error( GL_ES2_INVALID_VALUE, "LineWidth( -2)");
   aex_gl_es2_LineWidth( 2.0f);
   failed |= expect_error( GL_ES2_NO_ERROR, "LineWidth( 2)");
   width = 0.0f;
   aex_gl_es2_GetFloatv( GL_ES2_LINE_WIDTH, &width);
   failed |= check( width == 2.0f, "GL_LINE_WIDTH reports the stored width");

   if( failed)
      return( 1);

   printf( "program validation OK\n");
   return( 0);
}
