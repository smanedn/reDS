#pragma once

#include <string>
#include "PlatformOGL.h"

namespace reDS
{

struct RemasterShaderSet
{
    GLuint shadowProg = 0;
    GLuint gbufferProg = 0;
    GLuint gbufferTessProg = 0;
    GLuint transForwardProg = 0;
    GLuint aoProg = 0;
    GLuint aoBlurProg = 0;
    GLuint lightingProg = 0;
    GLuint dsCompositeProg = 0;
    GLuint displayBlitProg = 0;

    bool CompileAll(std::string& outError);
    void DestroyAll();
};

} // namespace reDS
