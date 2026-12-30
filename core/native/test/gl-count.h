// Link with --wrap for these GLES entry points; counts actual submissions, including nested map passes.
#pragma once
#include <GLES3/gl3.h>
namespace host_count {
struct Counts { unsigned draws=0,blits=0; unsigned long long triangles=0; };
inline Counts value;
inline void draw(GLenum mode,GLsizei n,GLsizei instances=1){
 ++value.draws;unsigned t=mode==GL_TRIANGLES?n/3:(mode==GL_TRIANGLE_STRIP||mode==GL_TRIANGLE_FAN)?(n>2?n-2:0):0;
 value.triangles+=static_cast<unsigned long long>(t)*instances;
}
}
extern "C" {
void __real_glDrawArrays(GLenum,GLint,GLsizei);
void __wrap_glDrawArrays(GLenum m,GLint f,GLsizei n){host_count::draw(m,n);__real_glDrawArrays(m,f,n);}
void __real_glDrawElements(GLenum,GLsizei,GLenum,const void*);
void __wrap_glDrawElements(GLenum m,GLsizei n,GLenum t,const void* p){host_count::draw(m,n);__real_glDrawElements(m,n,t,p);}
void __real_glDrawArraysInstanced(GLenum,GLint,GLsizei,GLsizei);
void __wrap_glDrawArraysInstanced(GLenum m,GLint f,GLsizei n,GLsizei k){host_count::draw(m,n,k);__real_glDrawArraysInstanced(m,f,n,k);}
void __real_glDrawElementsInstanced(GLenum,GLsizei,GLenum,const void*,GLsizei);
void __wrap_glDrawElementsInstanced(GLenum m,GLsizei n,GLenum t,const void* p,GLsizei k){host_count::draw(m,n,k);__real_glDrawElementsInstanced(m,n,t,p,k);}
void __real_glBlitFramebuffer(GLint,GLint,GLint,GLint,GLint,GLint,GLint,GLint,GLbitfield,GLenum);
void __wrap_glBlitFramebuffer(GLint a,GLint b,GLint c,GLint d,GLint e,GLint f,GLint g,GLint h,GLbitfield bits,GLenum filter){++host_count::value.blits;__real_glBlitFramebuffer(a,b,c,d,e,f,g,h,bits,filter);}
}
