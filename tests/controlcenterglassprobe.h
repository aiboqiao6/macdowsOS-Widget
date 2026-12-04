#pragma once
#include <QtTest>
#include <QOpenGLBuffer>
#include <QOpenGLContext>
#include <QOpenGLShaderProgram>
#include <QVector4D>
#include <cmath>
#include <QOpenGLFramebufferObject>
#include <QOpenGLFunctions>
#include <QJsonArray>
#include <QJsonDocument>
#include <array>
#include <memory>

namespace ControlCenterGlassProbe {
// Numerical validation of synthetic inputs only. No window, image export, or screen readback.
inline void verify(QOpenGLContext &context, const QByteArray &vertex, const QByteArray &fragment,
                   const QJsonObject &native) {
    auto *gl = context.functions();
    gl->initializeOpenGLFunctions();
    struct Textures {
        QOpenGLFunctions *gl; GLuint names[9]{};
        explicit Textures(QOpenGLFunctions *functions) : gl(functions) { gl->glGenTextures(9, names); }
        ~Textures() { gl->glDeleteTextures(9, names); }
    } textures(gl);
    QOpenGLBuffer quad(QOpenGLBuffer::VertexBuffer);
    const GLfloat vertices[]{-1,-1,0,0, 1,-1,1,0, 1,1,1,1, -1,-1,0,0, 1,1,1,1, -1,1,0,1};
    QVERIFY(quad.create()); QVERIFY(quad.bind()); quad.allocate(vertices, sizeof(vertices));
    const auto draw = [&](QOpenGLShaderProgram &program, int width, int height) {
        program.bind(); quad.bind(); gl->glViewport(0, 0, width, height);
        const int position = program.attributeLocation("a_position"), uv = program.attributeLocation("a_texcoord");
        if (position >= 0) {program.enableAttributeArray(position); program.setAttributeBuffer(position, GL_FLOAT, 0, 2, 4*sizeof(GLfloat));}
        if (uv >= 0) {program.enableAttributeArray(uv); program.setAttributeBuffer(uv, GL_FLOAT, 2*sizeof(GLfloat), 2, 4*sizeof(GLfloat));}
        gl->glDrawArrays(GL_TRIANGLES, 0, 6);
        if (position >= 0) program.disableAttributeArray(position);
        if (uv >= 0) program.disableAttributeArray(uv);
        program.release(); quad.release();
    };
    const auto textureParameters = [&] {
        gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    };
    const auto readPixel = [&](int x, int y) {
        GLfloat value[4]{}; gl->glReadPixels(x, y, 1, 1, GL_RGBA, GL_FLOAT, value);
        return QVector4D(value[0], value[1], value[2], value[3]);
    };
    gl->glDisable(GL_BLEND); gl->glDisable(GL_DITHER); gl->glDisable(GL_SCISSOR_TEST);
    QOpenGLFramebufferObjectFormat format; format.setAttachment(QOpenGLFramebufferObject::NoAttachment);
    format.setInternalTextureFormat(GL_RGBA16F);
    auto target = std::make_unique<QOpenGLFramebufferObject>(QSize(16, 12), format);
    if (!target->isValid()) {
        format.setInternalTextureFormat(GL_RGBA8);
        target = std::make_unique<QOpenGLFramebufferObject>(QSize(16, 12), format);
    }
    QVERIFY(target->isValid());
    const bool floatTarget = target->format().internalTextureFormat() == GL_RGBA16F;
    const qreal tolerance = floatTarget ? .0045 : .008;
    QFile kernelFile(":/qtglassflow/shaders/control_downsample_fragment.glsl"); QVERIFY(kernelFile.open(QIODevice::ReadOnly));
    QOpenGLShaderProgram kernel;
    QVERIFY2(kernel.addShaderFromSourceCode(QOpenGLShader::Vertex, vertex), qPrintable(kernel.log()));
    QVERIFY2(kernel.addShaderFromSourceCode(QOpenGLShader::Fragment, kernelFile.readAll()), qPrintable(kernel.log()));
    QVERIFY2(kernel.link(), qPrintable(kernel.log()));
    constexpr int sourceWidth = 33, sourceHeight = 25;
    std::array<GLubyte, sourceWidth*sourceHeight*4> pixels{};
    for (int y=0;y<sourceHeight;++y) for (int x=0;x<sourceWidth;++x) {
        const int offset = (y*sourceWidth+x)*4;
        const int alpha = 64+(x*17+y*29)%192;
        pixels[offset] = qMin(alpha, (x*37+y*13)%256);
        pixels[offset+1] = qMin(alpha, (x*11+y*47)%256);
        pixels[offset+2] = qMin(alpha, (x*53+y*7)%256);
        pixels[offset+3] = alpha;
    }
    gl->glActiveTexture(GL_TEXTURE0); gl->glBindTexture(GL_TEXTURE_2D, textures.names[0]); textureParameters();
    gl->glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, sourceWidth, sourceHeight, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
    target->bind(); kernel.bind(); kernel.setUniformValue("u_texture", 0);
    kernel.setUniformValue("u_texelSize", QVector2D(1.f/sourceWidth, 1.f/sourceHeight));
    draw(kernel, target->width(), target->height());
    const auto cpuSample = [&](qreal x, qreal y) {
        x=qBound(0.,x,qreal(sourceWidth-1)); y=qBound(0.,y,qreal(sourceHeight-1));
        const int x0=int(std::floor(x)), y0=int(std::floor(y));
        const auto pixel = [&](int px,int py) {
            const auto at=(py*sourceWidth+px)*4;
            return QVector4D(pixels[at]/255.f,pixels[at+1]/255.f,pixels[at+2]/255.f,pixels[at+3]/255.f);
        };
        const auto top=pixel(x0,y0)*(1-(x-x0))+pixel(qMin(x0+1,sourceWidth-1),y0)*(x-x0);
        const auto bottom=pixel(x0,qMin(y0+1,sourceHeight-1))*(1-(x-x0))+pixel(qMin(x0+1,sourceWidth-1),qMin(y0+1,sourceHeight-1))*(x-x0);
        return top*(1-(y-y0))+bottom*(y-y0);
    };
    qreal maximumError=0;
    const auto taps=native.value("kernel").toObject().value("taps").toArray(); QCOMPARE(taps.size(),13);
    for (const QPoint point : {QPoint(0,0), QPoint(8,6), QPoint(15,11), QPoint(1,10)}) {
        QVector4D expected;
        const qreal sx=(point.x()+.5)*sourceWidth/target->width()-.5;
        const qreal sy=(point.y()+.5)*sourceHeight/target->height()-.5;
        for (const auto &entry:taps) {
            const auto tap=entry.toObject(); const auto offset=tap.value("offset").toArray();
            expected+=cpuSample(sx+offset[0].toDouble(),sy+offset[1].toDouble())*tap.value("weight").toDouble();
        }
        const auto actual=readPixel(point.x(),point.y());
        for (int channel=0;channel<4;++channel) {
            maximumError=qMax(maximumError,qreal(qAbs(actual[channel]-expected[channel])));
            QVERIFY2(std::isfinite(actual[channel]) && qAbs(actual[channel]-expected[channel])<tolerance,
                     qPrintable(QString("Native 13-tap mismatch at %1,%2 channel %3: %4 vs %5").arg(point.x()).arg(point.y()).arg(channel).arg(actual[channel]).arg(expected[channel])));
        }
    }
    // Probe the actual production LOD/profile functions, using distinct constant colors per level.
    QByteArray code=fragment; code.replace("void main()", "void nativeMaterialMain()");
    code.insert(code.indexOf('\n')+1,"#define CONTEXT_MENU\n");
    code+="\nuniform float u_probeDistance;\nvoid main(){gl_FragColor=glassRefractedSample(vec2(0.0),u_probeDistance); }\n";
    QOpenGLShaderProgram sampler;
    QVERIFY2(sampler.addShaderFromSourceCode(QOpenGLShader::Vertex,vertex),qPrintable(sampler.log()));
    QVERIFY2(sampler.addShaderFromSourceCode(QOpenGLShader::Fragment,code),qPrintable(sampler.log()));
    QVERIFY2(sampler.link(),qPrintable(sampler.log()));
    GLint units[7]{};
    for (int level=0;level<=7;++level) {
        const int unit=level==0?0:level+1;
        gl->glActiveTexture(GL_TEXTURE0+unit); gl->glBindTexture(GL_TEXTURE_2D,textures.names[unit]); textureParameters();
        const GLfloat color[]{level/8.f,1-level/8.f,.375f,1.f};
        gl->glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,1,1,0,GL_RGBA,GL_FLOAT,color);
        if (level>0) units[level-1]=unit;
    }
    sampler.bind(); sampler.setUniformValue("u_blurredTex",0); sampler.setUniformValueArray("u_glassMips[0]",units,7);
    sampler.setUniformValue("u_backdropTransform",QVector4D(1,1,0,0));
    sampler.setUniformValue("u_glassMaxLod",7.f);
    sampler.setUniformValue("u_glassBlurAlpha",QVector4D(1,0,0,0)); sampler.setUniformValue("u_glassBlurDistances",QVector4D());
    sampler.setUniformValue("u_probeDistance",0.f);
    int lodProbes=0;
    const auto checkLod = [&](qreal lod) {
        draw(sampler,target->width(),target->height());
        const auto value=readPixel(8,6);
        const qreal expected=qBound(0.,lod,7.)/8;
        return std::isfinite(value.x()) && qAbs(value.x()-expected)<.005
            && qAbs(value.y()-(1-expected))<.005 && qAbs(value.w()-1)<.005;
    };
    for (const auto &entry:native.value("lodCases").toArray()) {
        const auto reference=entry.toObject(); sampler.bind(); sampler.setUniformValue("u_glassBlurRadius",float(reference.value("radius").toDouble()));
        QVERIFY(checkLod(reference.value("lod").toDouble())); ++lodProbes;
    }
    sampler.bind(); sampler.setUniformValue("u_glassBlurRadius",4.f);
    sampler.setUniformValue("u_glassBlurAlpha",QVector4D(1,.25,.5,.25));
    sampler.setUniformValue("u_glassBlurDistances",QVector4D(-12,-8,-4,0));
    for (const auto &entry:native.value("transitionCases").toArray()) {
        const auto reference=entry.toObject(); sampler.bind(); sampler.setUniformValue("u_probeDistance",float(reference.value("distance").toDouble()));
        QVERIFY(checkLod(reference.value("lod").toDouble())); ++lodProbes;
    }
    sampler.bind(); sampler.setUniformValue("u_glassBlurRadius", 4.f);
    sampler.setUniformValue("u_glassBlurAlpha", QVector4D(1, .9f, -.4f, -.5f));
    sampler.setUniformValue("u_glassBlurDistances", QVector4D(-100, -1, 0, 0));
    const std::array<QVector2D, 4> controlSamples{{{-150, 4}, {-1, .4f}, {-.5f, 1.2f}, {0, 4}}};
    for (const auto &sample : controlSamples) {
        sampler.bind();
        sampler.setUniformValue("u_probeDistance", sample.x());
        QVERIFY(checkLod(std::log2(sample.y() < 2.f ? 1 + .5f * sample.y() : sample.y())));
        ++lodProbes;
    }
    sampler.bind(); sampler.setUniformValue("u_glassMaxLod",0.f); QVERIFY(checkLod(0));
    gl->glActiveTexture(GL_TEXTURE0);
    // Exercise the complete material branch with synthetic colors, not just its sampling helpers.
    QOpenGLShaderProgram material; QByteArray materialCode=fragment;
    materialCode.insert(materialCode.indexOf('\n')+1,"#define CONTEXT_MENU\n");
    QVERIFY2(material.addShaderFromSourceCode(QOpenGLShader::Vertex,vertex),qPrintable(material.log()));
    QVERIFY2(material.addShaderFromSourceCode(QOpenGLShader::Fragment,materialCode),qPrintable(material.log()));
    QVERIFY2(material.link(),qPrintable(material.log()));
    material.bind();
    material.setUniformValue("u_objCenter",QVector2D(0,0));
    material.setUniformValue("u_objHalfSize",QVector2D(.75f,5.f/6));
    material.setUniformValue("u_objHalfSizePx",QVector2D(6,5));
    material.setUniformValue("u_objectRotation",QVector2D(1,0));
    material.setUniformValue("u_cornerRadiusPx",2.f);
    material.setUniformValue("u_continuousCorners",true);
    material.setUniformValue("u_edgeAaScale",1.f);
    material.setUniformValue("u_materialStyle",0);
    material.setUniformValue("u_controlCenterComposition",true);
    material.setUniformValue("u_blurredTex", 0);
    material.setUniformValue("u_controlOriginalTex", 0);
    material.setUniformValue("u_backdropTransform", QVector4D(1, 1, 0, 0));
    material.setUniformValue("u_controlYcc", QVector4D(0, 1, 1, 1));
    material.setUniformValue("u_wallpaperTintEnabled", true);
    gl->glBindTexture(GL_TEXTURE_2D, textures.names[0]);
    const GLfloat background[]{.1f, .2f, .3f, 1.f};
    gl->glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_FLOAT, background);
    material.setUniformValue("u_opacity",1.f);
    const auto drawMaterial=[&] {
        target->bind(); gl->glClearColor(0,0,0,0); gl->glClear(GL_COLOR_BUFFER_BIT);
        draw(material,target->width(),target->height());
    };
    const auto closeColor=[](const QVector4D &a,const QVector4D &b) {
        for (int c=0;c<4;++c) if (!std::isfinite(a[c]) || qAbs(a[c]-b[c])>.005f) return false;
        return true;
    };
    drawMaterial(); QVERIFY(closeColor(readPixel(8,6),QVector4D(.1f,.2f,.3f,1)));
    QVERIFY(closeColor(readPixel(0,0),QVector4D()));
    material.bind(); material.setUniformValue("u_opacity",.35f);
    drawMaterial(); QVERIFY(closeColor(readPixel(8,6),QVector4D(.1f,.2f,.3f,.35f)));
    // Sample the complete menu shader with opaque, constant source texels.
    // Expected RGB comes from the AIR order and QuartzCore's decoded YCbCr matrices.
    struct MenuProbe {
        bool dark;
        GLubyte texel[4];
        QVector4D face;
        QVector4D expected;
    };
    const std::array<MenuProbe, 2> menuProbes{{
        {false, {185, 166, 101, 255}, {.4f, 1.03f, 1.2f, .94f}, {.9202217f, .8292628f, .5179593f, 1.f}},
        {true, {13, 26, 38, 255}, {.125f, 1.125f, 1.3f, .45f}, {.1983786f, .2646436f, .3258279f, 1.f}}
    }};
    for (const auto &probe : menuProbes) {
        gl->glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, probe.texel);
        material.bind();
        material.setUniformValue("u_opacity", 1.f);
        material.setUniformValue("u_devicePixelRatio", 1.f);
        material.setUniformValue("u_controlCenterComposition", false);
        material.setUniformValue("u_appKitMenuComposition", true);
        material.setUniformValue("u_darkMode", probe.dark);
        material.setUniformValue("u_spotlightFace", probe.face);
        material.setUniformValue("u_menuBleed", QVector3D(63.f, 25.2f, probe.dark ? .8f : .5f));
        drawMaterial();
        const QVector4D actual = readPixel(8,6);
        QVERIFY2(closeColor(actual, probe.expected), qPrintable(QString("Menu RGB: %1, %2, %3")
            .arg(actual.x()).arg(actual.y()).arg(actual.z())));
    }
    const QString report=qEnvironmentVariable("MACDOWS_GLASS_NUMERIC_REPORT");
    if (!report.isEmpty()) {
        QFile file(report); QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(QJsonDocument(QJsonObject{{"nativeKernelTaps",13},{"kernelProbePixels",4},{"maximumChannelError",maximumError},
            {"lodAndProfileProbes",lodProbes},{"fallbackProbe",true},{"floatTarget",floatTarget},{"captures",false},{"materialProbes",5}}).toJson());
    }
}
}
