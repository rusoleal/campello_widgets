#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace systems::leal::campello_gpu
{
    class Texture;
}

namespace systems::leal::campello_widgets
{
    class FragmentShader;

    // ------------------------------------------------------------------
    // What campello_widgets_add_fragment_program() generates. Apps don't
    // fill these in by hand: they pass `<name>_program::desc()` to
    // FragmentProgram::fromDesc().
    // ------------------------------------------------------------------

    /** @brief The backend (and Apple SDK) a compiled binary is for. */
    enum class FragmentTarget
    {
        metalMacOS,
        metalIOS,
        metalIOSSimulator,
        spirv,  ///< Vulkan
        wgsl,   ///< WebGPU (text)
        dxil,   ///< Direct3D 12
    };

    /** @brief Where one shader parameter is bound, from slangc's reflection. */
    struct FragmentBinding
    {
        enum class Kind : std::uint8_t { none, buffer, texture, sampler };
        Kind          kind = Kind::none;
        std::uint32_t slot = 0;  ///< Metal: the [[buffer/texture/sampler(n)]] index; others: the binding

        bool used() const noexcept { return kind != Kind::none; }
    };

    /** @brief One backend's compiled program and its layout. */
    struct FragmentProgramBinary
    {
        FragmentTarget      target = FragmentTarget::metalMacOS;
        const std::uint8_t* data   = nullptr;  ///< static storage (the generated header)
        std::size_t         size   = 0;        ///< bytes (WGSL: without the terminating NUL)
        /// DXIL only: a blob holds one stage, so `data` is the pixel stage
        /// and these are the vertex stage's. Empty for every other target.
        const std::uint8_t* vertex_data = nullptr;
        std::size_t         vertex_size = 0;

        /// The uniform block's size in bytes, and each uniform float's byte
        /// offset in it, in declaration order (the layout differs per backend).
        std::uint32_t              uniform_bytes = 0;
        std::vector<std::uint32_t> float_offsets;

        FragmentBinding              builtins;  ///< CampelloBuiltins
        FragmentBinding              uniforms;  ///< CAMPELLO_UNIFORMS
        FragmentBinding              sampler;
        FragmentBinding              mask;
        std::vector<FragmentBinding> inputs;    ///< CAMPELLO_SAMPLER(0..)
    };

    /** @brief A uniform by name: its first float index and how many floats. */
    struct FragmentUniform
    {
        std::string   name;
        std::uint32_t first = 0;
        std::uint32_t count = 0;
    };

    /** @brief A program for every backend the build compiled it for. */
    struct FragmentProgramDesc
    {
        std::string                        name;
        std::vector<FragmentUniform>       uniforms;
        std::size_t                        float_count = 0;
        std::size_t                        input_count = 0;
        std::vector<FragmentProgramBinary> binaries;
    };

    /**
     * @brief A compiled fragment program (Flutter's `FragmentProgram`).
     *
     * Written in Slang against `campello_widgets/shaders/fragment.slang` and
     * compiled at build time by `campello_widgets_add_fragment_program()`
     * (cmake/CampelloWidgetsShaders.cmake). Use it through FragmentShader
     * instances: as `Paint::shader` (the shape is the mask) or as
     * `ImageFilter::shader()` (a layer is input 0).
     *
     * @code
     * #include "scanlines_program.h"
     * static const auto program = FragmentProgram::fromDesc(scanlines_program::desc());
     * auto shader = program->fragmentShader();
     * shader->setFloat("intensity", 0.6f);
     * @endcode
     */
    class FragmentProgram : public std::enable_shared_from_this<FragmentProgram>
    {
    public:
        /**
         * @brief The program in `desc`. Null if `desc` is inconsistent (a
         * binary whose offsets don't match the uniforms).
         */
        static std::shared_ptr<FragmentProgram> fromDesc(const FragmentProgramDesc& desc);

        /** @brief A new instance, with its own uniforms and images (all 0 / none). */
        std::shared_ptr<FragmentShader> fragmentShader() const;

        /** @brief Uniform floats (a float2 counts 2, a float4 4). */
        std::size_t uniformFloatCount() const noexcept { return desc_.float_count; }
        /** @brief Input images the program declares (CAMPELLO_SAMPLER). */
        std::size_t samplerCount() const noexcept { return desc_.input_count; }

        const std::string& name() const noexcept { return desc_.name; }
        const FragmentProgramDesc& desc() const noexcept { return desc_; }

        /** @brief The binary for `target`, or null if the build didn't make one. */
        const FragmentProgramBinary* binary(FragmentTarget target) const noexcept;

        /** @brief The float index of `uniform`'s `component`, if it has one. */
        std::optional<std::size_t> floatIndex(std::string_view uniform, std::size_t component = 0) const noexcept;

        /** @brief Unique per program for the process: backends key pipelines on it. */
        std::uint64_t id() const noexcept { return id_; }

    private:
        explicit FragmentProgram(FragmentProgramDesc desc);
        FragmentProgramDesc desc_;
        std::uint64_t       id_;
    };

    /**
     * @brief A FragmentProgram with uniform values and images (Flutter's
     * `FragmentShader`).
     *
     * Uniforms are numbered in declaration order, one per float: a
     * `float2 center` declared after `float intensity` is indices 1 and 2.
     * Setting one is cheap and takes effect the next frame it is drawn;
     * nothing is time-dependent unless a uniform says so.
     */
    class FragmentShader
    {
    public:
        explicit FragmentShader(std::shared_ptr<const FragmentProgram> program);

        /** @brief Sets uniform float `index`; ignored out of range. */
        void setFloat(std::size_t index, float value) noexcept;
        /**
         * @brief Sets component `component` of the uniform named `uniform`.
         * @return false if there is no such uniform or component.
         */
        bool setFloat(std::string_view uniform, float value, std::size_t component = 0) noexcept;
        /** @brief Sets input image `index` (an ImageFilter's layer replaces input 0). */
        void setImageSampler(std::size_t index, std::shared_ptr<campello_gpu::Texture> image);

        float getFloat(std::size_t index) const noexcept;

        const FragmentProgram& program() const noexcept { return *program_; }
        const std::vector<float>& floats() const noexcept { return floats_; }
        const std::vector<std::shared_ptr<campello_gpu::Texture>>& images() const noexcept { return images_; }

        /**
         * @brief The uniform block for `binary`: `binary.uniform_bytes`
         * bytes, each float at its offset, the rest 0.
         */
        std::vector<std::uint8_t> packUniforms(const FragmentProgramBinary& binary) const;

    private:
        std::shared_ptr<const FragmentProgram>               program_;
        std::vector<float>                                   floats_;
        std::vector<std::shared_ptr<campello_gpu::Texture>>  images_;
    };

    /**
     * @brief The engine's values for one run (CampelloBuiltins in
     * fragment.slang); the same layout on every backend.
     */
    struct FragmentBuiltins
    {
        float size[2]     = {0.0f, 0.0f};  ///< logical pixels
        float origin[2]   = {0.0f, 0.0f};  ///< logical pixels
        float pixel_ratio = 1.0f;
        float use_mask    = 0.0f;
        float padding[2]  = {0.0f, 0.0f};
    };
    static_assert(sizeof(FragmentBuiltins) == 32);

} // namespace systems::leal::campello_widgets
