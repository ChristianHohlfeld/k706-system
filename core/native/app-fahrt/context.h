#pragma once
#include <GLES3/gl3.h>
namespace fahrt_gl { extern thread_local bool lost;
void buffers(GLsizei n,const GLuint* p);
void textures(GLsizei n,const GLuint* p);
void vaos(GLsizei n,const GLuint* p);
void fbos(GLsizei n,const GLuint* p);
void rbos(GLsizei n,const GLuint* p);
void queries(GLsizei n,const GLuint* p);
void program(GLuint p);
void shader(GLuint p);
}
#define glDeleteBuffers fahrt_gl::buffers
#define glDeleteTextures fahrt_gl::textures
#define glDeleteVertexArrays fahrt_gl::vaos
#define glDeleteFramebuffers fahrt_gl::fbos
#define glDeleteRenderbuffers fahrt_gl::rbos
#define glDeleteQueries fahrt_gl::queries
#define glDeleteProgram fahrt_gl::program
#define glDeleteShader fahrt_gl::shader
