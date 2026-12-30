#include "context.h"
#undef glDeleteBuffers
#undef glDeleteTextures
#undef glDeleteVertexArrays
#undef glDeleteFramebuffers
#undef glDeleteRenderbuffers
#undef glDeleteQueries
#undef glDeleteProgram
#undef glDeleteShader
namespace fahrt_gl {
thread_local bool lost=false;
void buffers(GLsizei n,const GLuint* p){if(!lost)glDeleteBuffers(n,p);}
void textures(GLsizei n,const GLuint* p){if(!lost)glDeleteTextures(n,p);}
void vaos(GLsizei n,const GLuint* p){if(!lost)glDeleteVertexArrays(n,p);}
void fbos(GLsizei n,const GLuint* p){if(!lost)glDeleteFramebuffers(n,p);}
void rbos(GLsizei n,const GLuint* p){if(!lost)glDeleteRenderbuffers(n,p);}
void queries(GLsizei n,const GLuint* p){if(!lost)glDeleteQueries(n,p);}
void program(GLuint p){if(!lost)glDeleteProgram(p);}
void shader(GLuint p){if(!lost)glDeleteShader(p);}
}
