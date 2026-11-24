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

/* Host-installed log and debug callbacks.
 *
 * The API log is written to gl_es2_context::log_file_ when a host sets one. A
 * host that does not want to own a FILE* installs a callback instead; this test
 * checks that the callback receives complete lines even for calls that are
 * logged in pieces (glShaderSource), and that the debug callback reports each
 * error once, without polling glGetError().
 *
 * The context is created through the public lifetime API, so the test also
 * covers installing the callbacks on a context the host owns.
 */

#include <mulle-aex-gl/gl_es2_impl.h>
#include <mulle-aex-gl/gl_es2_context.h>
#include <mulle-aex-gl/thread_context.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>


#define CAPTURE_SIZE 4096


struct capture
{
   char   text[ CAPTURE_SIZE];
   int    calls;
};


static void   capture_append( struct capture *capture, const char *text)
{
   size_t   used;
   size_t   room;

   used = strlen( capture->text);
   room = sizeof( capture->text) - used - 1;
   if( room)
      strncat( capture->text, text, room);
   capture->calls++;
}


static void   log_callback( void *user_data, const char *text)
{
   capture_append( (struct capture *) user_data, text);
}


static void   debug_callback( void *user_data, const char *text)
{
   capture_append( (struct capture *) user_data, text);
}


static int   check( int condition, const char *message)
{
   if( condition)
      return( 0);

   fprintf( stderr, "FAILED: %s\n", message);
   return( 1);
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
   struct capture   log;
   struct capture   debug;
   struct gl_es2_context   *context;
   gl_es2_uint   shader;
   int   failed;
   int   r;

   context = calloc( 1, sizeof( *context));
   if( ! context)
   {
      fprintf( stderr, "calloc failed\n");
      return( 1);
   }
   gl_es2_ctx_init( context);
   r = gl_es2_ctx_complete_initialization( context);
   if( r)
   {
      fprintf( stderr, "gl_es2_ctx_complete_initialization failed: %d\n", r);
      gl_es2_ctx_cleanup( context);
      free( context);
      return( 1);
   }
   tc_set_context( context);

   memset( &log, 0, sizeof( log));
   memset( &debug, 0, sizeof( debug));

   /* 1. A plain call arrives as one complete line. */
   gl_es2_ctx_set_log_callback( context, log_callback, &log);
   aex_gl_es2_ClearColor( 0.25f, 0.5f, 0.75f, 1.0f);
   failed = check( log.calls == 1, "one log call for glClearColor");
   failed |= check( strstr( log.text, "glClearColor(") != NULL,
                    "log text names glClearColor");
   failed |= check( log.text[ strlen( log.text) - 1] == '\n',
                    "log text is newline terminated");

   /* 2. A call that is logged in pieces arrives as one complete line. */
   memset( &log, 0, sizeof( log));
   shader = aex_gl_es2_CreateShader( GL_ES2_VERTEX_SHADER);
   memset( &log, 0, sizeof( log));
   aex_gl_es2_ShaderSource( shader, 1, &vertex_source, NULL);
   failed |= check( log.calls == 1, "one log call for glShaderSource");
   failed |= check( strstr( log.text, "glShaderSource(") != NULL,
                    "log text names glShaderSource");
   failed |= check( strstr( log.text, ");\n") != NULL,
                    "glShaderSource line is complete");
   {
      size_t   length = strlen( log.text);
      failed |= check( length > 0 && log.text[ length - 1] == '\n',
                       "glShaderSource line ends with a newline");
      failed |= check( strchr( log.text, '\n') == log.text + length - 1,
                       "glShaderSource line has a single newline");
   }

   /* 3. The debug callback reports an error once, without glGetError(). */
   gl_es2_ctx_set_debug_callback( context, debug_callback, &debug);
   aex_gl_es2_Enable( GL_ES2_TEXTURE_2D);   /* not a valid GLES2 capability */
   failed |= check( debug.calls == 1, "one debug call for the first error");
   failed |= check( strstr( debug.text, "GL_INVALID_ENUM") != NULL,
                    "debug text names GL_INVALID_ENUM");
   aex_gl_es2_Enable( GL_ES2_TEXTURE_2D);   /* error is already latched */
   failed |= check( debug.calls == 1, "no second debug call while latched");
   failed |= check( aex_gl_es2_GetError() == GL_ES2_INVALID_ENUM,
                    "glGetError reports GL_INVALID_ENUM");

   /* 4. Removing the log callback stops delivery. */
   gl_es2_ctx_set_log_callback( context, NULL, NULL);
   memset( &log, 0, sizeof( log));
   aex_gl_es2_ClearColor( 0.0f, 0.0f, 0.0f, 0.0f);
   failed |= check( log.calls == 0, "no log calls after removing the callback");

   gl_es2_ctx_set_debug_callback( context, NULL, NULL);
   tc_set_context( NULL);
   gl_es2_ctx_cleanup( context);
   free( context);

   if( failed)
      return( 1);

   printf( "log callback OK\n");
   return( 0);
}
