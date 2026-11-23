// Deliberately broken on both sides: unmatched braces, an undeclared name, a
// bad swizzle and a missing semicolon. Seeds like this keep the fuzzer near the
// error-recovery paths, which is where compile-time leaks have lived.
void main()
{
   gl_Position = vec4( 0.0)
}
void main()
{
   gl_FragColor = foo.rgba;
}
