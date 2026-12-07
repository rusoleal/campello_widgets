#include "android_text_rasterizer.hpp"
#include "../ui/font_registry_internal.hpp"
#include <campello_widgets/ui/rect.hpp>

#include <android/api-level.h>

#include <jni.h>
#include <android/log.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace systems::leal::campello_widgets
{

#define LOG_TAG "campello_widgets"
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, __VA_ARGS__)

static JavaVM* g_rasterizer_java_vm = nullptr;

void setAndroidJavaVM(JavaVM* vm)
{
    g_rasterizer_java_vm = vm;
}

static JNIEnv* getAndroidJniEnv()
{
    if (!g_rasterizer_java_vm) return nullptr;

    JNIEnv* env = nullptr;
    if (g_rasterizer_java_vm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6) == JNI_OK)
        return env;

    if (g_rasterizer_java_vm->AttachCurrentThread(&env, nullptr) == JNI_OK)
        return env;

    return nullptr;
}

static int colorToArgb(const Color& c)
{
    int a = static_cast<int>(std::clamp(c.a, 0.0f, 1.0f) * 255.0f);
    int r = static_cast<int>(std::clamp(c.r, 0.0f, 1.0f) * 255.0f);
    int g = static_cast<int>(std::clamp(c.g, 0.0f, 1.0f) * 255.0f);
    int b = static_cast<int>(std::clamp(c.b, 0.0f, 1.0f) * 255.0f);
    return (a << 24) | (r << 16) | (g << 8) | b;
}

// ---------------------------------------------------------------------------
// Construction / destruction
// ---------------------------------------------------------------------------

AndroidTextRasterizer::AndroidTextRasterizer()
{
    available_ = initializeJni();
}

AndroidTextRasterizer::~AndroidTextRasterizer()
{
    releaseJni();
}

// ---------------------------------------------------------------------------
// JNI caching
// ---------------------------------------------------------------------------

bool AndroidTextRasterizer::initializeJni()
{
    JNIEnv* env = getAndroidJniEnv();
    if (!env) {
        LOGE("AndroidTextRasterizer: failed to get JNI env");
        return false;
    }

    // FindClass() returns a *local* reference, valid only in this thread's
    // local-ref table and only for the duration of this call — but
    // measure()/rasterize() below run on whichever thread calls into this
    // rasterizer (the raster thread, via RasterThread, not necessarily the
    // thread that constructed this object). Promote each to a global ref so
    // it stays valid across threads and beyond this function; otherwise
    // Android's JNI aborts the process with "jclass is an invalid local
    // reference: reference outside the table" the first time a cached
    // class is used from a different thread.
    auto globalClassRef = [&](const char* name) -> jclass {
        jclass local = env->FindClass(name);
        if (!local) return nullptr;
        auto global = static_cast<jclass>(env->NewGlobalRef(local));
        env->DeleteLocalRef(local);
        return global;
    };

    jni_.bitmap_cls             = globalClassRef("android/graphics/Bitmap");
    jni_.bitmap_config_cls      = globalClassRef("android/graphics/Bitmap$Config");
    jni_.canvas_cls              = globalClassRef("android/graphics/Canvas");
    jni_.paint_cls               = globalClassRef("android/graphics/Paint");
    jni_.paint_font_metrics_cls  = globalClassRef("android/graphics/Paint$FontMetrics");

    if (!jni_.bitmap_cls || !jni_.bitmap_config_cls || !jni_.canvas_cls ||
        !jni_.paint_cls || !jni_.paint_font_metrics_cls)
    {
        LOGE("AndroidTextRasterizer: failed to find JNI classes");
        return false;
    }

    // Cache methods
    jni_.bitmap_create_ = env->GetStaticMethodID(
        jni_.bitmap_cls, "createBitmap",
        "(IILandroid/graphics/Bitmap$Config;)Landroid/graphics/Bitmap;");
    jni_.bitmap_copy_pixels_to_buffer_ = env->GetMethodID(
        jni_.bitmap_cls, "copyPixelsToBuffer", "(Ljava/nio/Buffer;)V");

    jni_.canvas_ctor_ = env->GetMethodID(
        jni_.canvas_cls, "<init>", "(Landroid/graphics/Bitmap;)V");
    jni_.canvas_draw_text_ = env->GetMethodID(
        jni_.canvas_cls, "drawText",
        "(Ljava/lang/String;FFLandroid/graphics/Paint;)V");

    jni_.paint_ctor_ = env->GetMethodID(
        jni_.paint_cls, "<init>", "()V");
    jni_.paint_set_color_ = env->GetMethodID(
        jni_.paint_cls, "setColor", "(I)V");
    jni_.paint_set_text_size_ = env->GetMethodID(
        jni_.paint_cls, "setTextSize", "(F)V");
    jni_.paint_set_antialias_ = env->GetMethodID(
        jni_.paint_cls, "setAntiAlias", "(Z)V");
    jni_.paint_set_subpixel_text_ = env->GetMethodID(jni_.paint_cls, "setSubpixelText", "(Z)V");
    jni_.paint_set_hinting_       = env->GetMethodID(jni_.paint_cls, "setHinting", "(I)V");
    jni_.paint_measure_text_ = env->GetMethodID(
        jni_.paint_cls, "measureText", "(Ljava/lang/String;)F");
    jni_.paint_get_font_metrics_ = env->GetMethodID(
        jni_.paint_cls, "getFontMetrics", "()Landroid/graphics/Paint$FontMetrics;");

    jni_.argb_8888_field_ = env->GetStaticFieldID(
        jni_.bitmap_config_cls, "ARGB_8888", "Landroid/graphics/Bitmap$Config;");
    jni_.ascent_field_ = env->GetFieldID(jni_.paint_font_metrics_cls, "ascent", "F");
    jni_.descent_field_ = env->GetFieldID(jni_.paint_font_metrics_cls, "descent", "F");

    // Fonts. Typeface by name and the Paint setters exist on every version;
    // building a typeface from bytes (a registered font) needs API 29.
    jni_.typeface_cls    = globalClassRef("android/graphics/Typeface");
    jni_.paint_style_cls = globalClassRef("android/graphics/Paint$Style");
    if (jni_.typeface_cls)
        jni_.typeface_create_ = env->GetStaticMethodID(jni_.typeface_cls, "create",
            "(Ljava/lang/String;I)Landroid/graphics/Typeface;");
    jni_.paint_set_typeface_ = env->GetMethodID(jni_.paint_cls, "setTypeface",
        "(Landroid/graphics/Typeface;)Landroid/graphics/Typeface;");
    jni_.paint_set_letter_spacing_ = env->GetMethodID(jni_.paint_cls, "setLetterSpacing", "(F)V");
    jni_.paint_set_style_ = env->GetMethodID(jni_.paint_cls, "setStyle", "(Landroid/graphics/Paint$Style;)V");
    jni_.paint_set_stroke_width_ = env->GetMethodID(jni_.paint_cls, "setStrokeWidth", "(F)V");
    if (jni_.paint_style_cls)
        jni_.fill_and_stroke_field_ = env->GetStaticFieldID(jni_.paint_style_cls, "FILL_AND_STROKE",
            "Landroid/graphics/Paint$Style;");
    if (android_get_device_api_level() >= 29)
    {
        jni_.font_builder_cls           = globalClassRef("android/graphics/fonts/Font$Builder");
        jni_.font_family_builder_cls    = globalClassRef("android/graphics/fonts/FontFamily$Builder");
        jni_.custom_fallback_builder_cls = globalClassRef("android/graphics/Typeface$CustomFallbackBuilder");
        if (jni_.font_builder_cls && jni_.font_family_builder_cls && jni_.custom_fallback_builder_cls)
        {
            jni_.font_builder_ctor_ = env->GetMethodID(jni_.font_builder_cls, "<init>", "(Ljava/nio/ByteBuffer;)V");
            jni_.font_builder_set_ttc_index_ = env->GetMethodID(jni_.font_builder_cls, "setTtcIndex",
                "(I)Landroid/graphics/fonts/Font$Builder;");
            jni_.font_builder_build_ = env->GetMethodID(jni_.font_builder_cls, "build", "()Landroid/graphics/fonts/Font;");
            jni_.font_family_builder_ctor_ = env->GetMethodID(jni_.font_family_builder_cls, "<init>",
                "(Landroid/graphics/fonts/Font;)V");
            jni_.font_family_builder_build_ = env->GetMethodID(jni_.font_family_builder_cls, "build",
                "()Landroid/graphics/fonts/FontFamily;");
            jni_.custom_fallback_ctor_ = env->GetMethodID(jni_.custom_fallback_builder_cls, "<init>",
                "(Landroid/graphics/fonts/FontFamily;)V");
            jni_.custom_fallback_build_ = env->GetMethodID(jni_.custom_fallback_builder_cls, "build",
                "()Landroid/graphics/Typeface;");
        }
    }
    if (env->ExceptionCheck()) env->ExceptionClear();  // a missing method: that feature stays off

    if (!jni_.bitmap_create_ || !jni_.bitmap_copy_pixels_to_buffer_ ||
        !jni_.canvas_ctor_ || !jni_.canvas_draw_text_ ||
        !jni_.paint_ctor_ || !jni_.paint_set_color_ ||
        !jni_.paint_set_text_size_ || !jni_.paint_set_antialias_ ||
        !jni_.paint_measure_text_ || !jni_.paint_get_font_metrics_ ||
        !jni_.argb_8888_field_ || !jni_.ascent_field_ || !jni_.descent_field_)
    {
        LOGE("AndroidTextRasterizer: failed to cache JNI methods");
        return false;
    }

    return true;
}

void AndroidTextRasterizer::releaseJni()
{
    JNIEnv* env = getAndroidJniEnv();
    if (!env) return;

    if (jni_.bitmap_cls)             env->DeleteGlobalRef(jni_.bitmap_cls);
    if (jni_.bitmap_config_cls)      env->DeleteGlobalRef(jni_.bitmap_config_cls);
    if (jni_.canvas_cls)             env->DeleteGlobalRef(jni_.canvas_cls);
    if (jni_.paint_cls)              env->DeleteGlobalRef(jni_.paint_cls);
    if (jni_.paint_font_metrics_cls) env->DeleteGlobalRef(jni_.paint_font_metrics_cls);
    for (jclass c : {jni_.typeface_cls, jni_.paint_style_cls, jni_.font_builder_cls,
                     jni_.font_family_builder_cls, jni_.custom_fallback_builder_cls})
        if (c) env->DeleteGlobalRef(c);
    {
        std::lock_guard<std::mutex> lock(typefaces_mutex_);
        for (auto& [key, typeface] : typefaces_)
            if (typeface) env->DeleteGlobalRef(typeface);
        typefaces_.clear();
    }

    jni_ = JniRefs{};
}

// ---------------------------------------------------------------------------
// Fonts
// ---------------------------------------------------------------------------

jobject AndroidTextRasterizer::typeface(JNIEnv* env, const TextStyle& style)
{
    const auto registered = detail::matchRegisteredFace(style);
    const bool bold = style.font_weight == FontWeight::bold;
    std::string key = registered ? "#" + std::to_string(registered->face->id)
                                 : style.font_family + (bold ? "|b" : "|") + (style.italic ? "i" : "");
    if (!registered && style.font_family.empty() && !bold && !style.italic) return nullptr;  // the default

    std::lock_guard<std::mutex> lock(typefaces_mutex_);
    if (auto it = typefaces_.find(key); it != typefaces_.end()) return it->second;

    jobject local = nullptr;
    if (registered && jni_.font_builder_ctor_ && jni_.font_builder_build_ && jni_.custom_fallback_build_)
    {
        // The registry keeps the bytes for the life of the process, so a
        // direct buffer over them stays valid.
        const auto& face = *registered->face;
        jobject buffer = env->NewDirectByteBuffer(const_cast<std::uint8_t*>(face.data->data()),
                                                  static_cast<jlong>(face.data->size()));
        jobject builder = buffer ? env->NewObject(jni_.font_builder_cls, jni_.font_builder_ctor_, buffer) : nullptr;
        if (builder && face.index > 0)
        {
            jobject same = env->CallObjectMethod(builder, jni_.font_builder_set_ttc_index_, static_cast<jint>(face.index));
            if (same) env->DeleteLocalRef(same);
        }
        jobject font = builder ? env->CallObjectMethod(builder, jni_.font_builder_build_) : nullptr;
        if (env->ExceptionCheck()) { env->ExceptionClear(); font = nullptr; }  // IOException: not a font
        jobject family_builder = font ? env->NewObject(jni_.font_family_builder_cls, jni_.font_family_builder_ctor_, font) : nullptr;
        jobject family = family_builder ? env->CallObjectMethod(family_builder, jni_.font_family_builder_build_) : nullptr;
        jobject fallback = family ? env->NewObject(jni_.custom_fallback_builder_cls, jni_.custom_fallback_ctor_, family) : nullptr;
        local = fallback ? env->CallObjectMethod(fallback, jni_.custom_fallback_build_) : nullptr;
        if (env->ExceptionCheck()) { env->ExceptionClear(); local = nullptr; }
        for (jobject o : {buffer, builder, font, family_builder, family, fallback})
            if (o) env->DeleteLocalRef(o);
        if (!local) LOGE("AndroidTextRasterizer: can't make a typeface for the registered font '%s'", face.family.c_str());
    }
    else if (!registered && jni_.typeface_create_)
    {
        // An installed family by name (null: the default), Typeface.BOLD 1, ITALIC 2.
        const jint flags = (bold ? 1 : 0) | (style.italic ? 2 : 0);
        jstring name = style.font_family.empty() ? nullptr : env->NewStringUTF(style.font_family.c_str());
        local = env->CallStaticObjectMethod(jni_.typeface_cls, jni_.typeface_create_, name, flags);
        if (env->ExceptionCheck()) { env->ExceptionClear(); local = nullptr; }
        if (name) env->DeleteLocalRef(name);
    }
    jobject global = local ? env->NewGlobalRef(local) : nullptr;
    if (local) env->DeleteLocalRef(local);
    typefaces_[key] = global;
    return global;
}

float AndroidTextRasterizer::applyFont(JNIEnv* env, jobject paint, const TextStyle& style, bool drawing)
{
    if (jobject face = typeface(env, style); face && jni_.paint_set_typeface_)
    {
        jobject previous = env->CallObjectMethod(paint, jni_.paint_set_typeface_, face);
        if (previous) env->DeleteLocalRef(previous);
    }
    if (!drawing) return 0.0f;
    const auto registered = detail::matchRegisteredFace(style);
    if (registered && registered->synthetic_bold && jni_.paint_set_style_ && jni_.fill_and_stroke_field_)
    {
        jobject fill_and_stroke = env->GetStaticObjectField(jni_.paint_style_cls, jni_.fill_and_stroke_field_);
        env->CallVoidMethod(paint, jni_.paint_set_style_, fill_and_stroke);
        if (fill_and_stroke) env->DeleteLocalRef(fill_and_stroke);
        env->CallVoidMethod(paint, jni_.paint_set_stroke_width_, detail::syntheticBoldWidth(style.font_size));
    }
    if (style.letter_spacing != 0.0f && style.font_size > 0.0f && jni_.paint_set_letter_spacing_)
    {
        env->CallVoidMethod(paint, jni_.paint_set_letter_spacing_, style.letter_spacing / style.font_size);
        return -style.letter_spacing * 0.5f;
    }
    return 0.0f;
}

// ---------------------------------------------------------------------------
// measure
// ---------------------------------------------------------------------------

Size AndroidTextRasterizer::measure(const TextSpan& span)
{
    if (!available_ || span.text.empty()) {
        const float char_width  = span.style.font_size * 0.6f;
        const float line_height = span.style.font_size * 1.2f;
        return Size{ char_width * static_cast<float>(span.text.size()), line_height };
    }

    JNIEnv* env = getAndroidJniEnv();
    if (!env) {
        const float char_width  = span.style.font_size * 0.6f;
        const float line_height = span.style.font_size * 1.2f;
        return Size{ char_width * static_cast<float>(span.text.size()), line_height };
    }

    jobject paint = env->NewObject(jni_.paint_cls, jni_.paint_ctor_);
    if (!paint) return Size{};

    env->CallVoidMethod(paint, jni_.paint_set_text_size_, span.style.font_size);
    env->CallVoidMethod(paint, jni_.paint_set_antialias_, true);
    // As every other platform: unhinted outlines at exact advances (Android
    // otherwise rounds each glyph's advance to a whole pixel).
    if (jni_.paint_set_subpixel_text_) env->CallVoidMethod(paint, jni_.paint_set_subpixel_text_, true);
    if (jni_.paint_set_hinting_) env->CallVoidMethod(paint, jni_.paint_set_hinting_, 0 /*HINTING_OFF*/);
    applyFont(env, paint, span.style, /*drawing=*/false);  // width without letter spacing (TextSystem adds it)

    jstring jtext = env->NewStringUTF(span.text.c_str());
    float width = env->CallFloatMethod(paint, jni_.paint_measure_text_, jtext);
    env->DeleteLocalRef(jtext);

    if (const auto registered = detail::matchRegisteredFace(span.style))
    {
        env->DeleteLocalRef(paint);
        const auto& f = *registered->face;
        const float size = span.style.font_size;
        return Size{width, f.ascent(size) + f.descent(size) + f.leading(size)};
    }

    jobject fm = env->CallObjectMethod(paint, jni_.paint_get_font_metrics_);
    float ascent = 0.0f, descent = 0.0f;
    if (fm) {
        ascent  = env->GetFloatField(fm, jni_.ascent_field_);
        descent = env->GetFloatField(fm, jni_.descent_field_);
        env->DeleteLocalRef(fm);
    }
    float height = descent - ascent;
    if (height <= 0.0f) height = span.style.font_size * 1.2f;

    env->DeleteLocalRef(paint);

    return Size{ width, height };
}

// ---------------------------------------------------------------------------
// rasterize
// ---------------------------------------------------------------------------

AndroidTextRasterizer::Bitmap AndroidTextRasterizer::rasterize(const TextSpan& span)
{
    Bitmap bmp;
    if (!available_ || span.text.empty()) return bmp;

    JNIEnv* env = getAndroidJniEnv();
    if (!env) return bmp;

    // One Paint (and one jstring) does double duty for both measuring and
    // drawing below — this used to be two separate JNI round-trips (this
    // function called measure(), which built its own throwaway Paint and
    // re-measured everything a second time), doubling the JNI overhead of
    // an already-expensive per-glyph-run call.
    jobject paint = env->NewObject(jni_.paint_cls, jni_.paint_ctor_);
    if (!paint) return bmp;

    env->CallVoidMethod(paint, jni_.paint_set_color_, colorToArgb(span.style.color));
    env->CallVoidMethod(paint, jni_.paint_set_text_size_, span.style.font_size);
    env->CallVoidMethod(paint, jni_.paint_set_antialias_, true);
    // As every other platform: unhinted outlines at exact advances (Android
    // otherwise rounds each glyph's advance to a whole pixel).
    if (jni_.paint_set_subpixel_text_) env->CallVoidMethod(paint, jni_.paint_set_subpixel_text_, true);
    if (jni_.paint_set_hinting_) env->CallVoidMethod(paint, jni_.paint_set_hinting_, 0 /*HINTING_OFF*/);
    const float x = applyFont(env, paint, span.style, /*drawing=*/true);

    jstring jtext = env->NewStringUTF(span.text.c_str());
    float width = env->CallFloatMethod(paint, jni_.paint_measure_text_, jtext);

    jobject fm = env->CallObjectMethod(paint, jni_.paint_get_font_metrics_);
    float ascent = 0.0f, descent = 0.0f;
    if (fm) {
        ascent  = env->GetFloatField(fm, jni_.ascent_field_);
        descent = env->GetFloatField(fm, jni_.descent_field_);
        env->DeleteLocalRef(fm);
    }
    // A registered font: its own line metrics, the same on every platform;
    // the baseline at ascent + leading from the top (TextMetrics::baseline()).
    float baseline = -ascent;
    float height = descent - ascent;
    if (const auto registered = detail::matchRegisteredFace(span.style))
    {
        const auto& f = *registered->face;
        const float size = span.style.font_size;
        baseline = f.leading(size) + f.ascent(size);
        height   = baseline + f.descent(size);
    }
    if (height <= 0.0f) height = span.style.font_size * 1.2f;

    int w = static_cast<int>(std::ceil(width));
    int h = static_cast<int>(std::ceil(height));
    if (w <= 0 || h <= 0) {
        env->DeleteLocalRef(jtext);
        env->DeleteLocalRef(paint);
        return bmp;
    }

    // Get ARGB_8888 config
    jobject config = env->GetStaticObjectField(
        jni_.bitmap_config_cls, jni_.argb_8888_field_);
    if (!config) {
        env->DeleteLocalRef(jtext);
        env->DeleteLocalRef(paint);
        return bmp;
    }

    // Create bitmap
    jobject bitmap = env->CallStaticObjectMethod(
        jni_.bitmap_cls, jni_.bitmap_create_, w, h, config);
    env->DeleteLocalRef(config);
    if (!bitmap) {
        env->DeleteLocalRef(jtext);
        env->DeleteLocalRef(paint);
        return bmp;
    }

    // Create canvas
    jobject canvas = env->NewObject(jni_.canvas_cls, jni_.canvas_ctor_, bitmap);
    if (!canvas) {
        env->DeleteLocalRef(bitmap);
        env->DeleteLocalRef(jtext);
        env->DeleteLocalRef(paint);
        return bmp;
    }

    // Draw text at the baseline (y = -ascent places the top of the text at y=0).
    env->CallVoidMethod(canvas, jni_.canvas_draw_text_, jtext, x, baseline, paint);
    env->DeleteLocalRef(jtext);

    // Read pixels into C++ buffer
    bmp.width  = w;
    bmp.height = h;
    bmp.pixels.resize(static_cast<size_t>(w) * h * 4);

    jobject byte_buffer = env->NewDirectByteBuffer(
        bmp.pixels.data(), static_cast<jlong>(bmp.pixels.size()));
    if (byte_buffer) {
        env->CallVoidMethod(bitmap, jni_.bitmap_copy_pixels_to_buffer_, byte_buffer);
        env->DeleteLocalRef(byte_buffer);
    }

    // An ARGB_8888 Bitmap's buffer is R,G,B,A bytes; TextBitmap::pixels is
    // BGRA8 (uploaded as bgra8unorm). Without this, coloured text came out
    // with red and blue swapped (blue as orange, teal as olive).
    for (size_t i = 0; i + 3 < bmp.pixels.size(); i += 4)
        std::swap(bmp.pixels[i], bmp.pixels[i + 2]);

    env->DeleteLocalRef(paint);
    env->DeleteLocalRef(canvas);
    env->DeleteLocalRef(bitmap);

    return bmp;
}

std::unique_ptr<ITextRasterizer> createPlatformTextRasterizer()
{
    return std::make_unique<AndroidTextRasterizer>();
}

} // namespace systems::leal::campello_widgets
