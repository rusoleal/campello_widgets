#include <campello_widgets/ui/fragment_program.hpp>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>

namespace systems::leal::campello_widgets
{
    namespace
    {
        std::atomic<std::uint64_t> next_program_id{1};
    }

    FragmentProgram::FragmentProgram(FragmentProgramDesc desc)
        : desc_(std::move(desc))
        , id_(next_program_id.fetch_add(1))
    {
    }

    std::shared_ptr<FragmentProgram> FragmentProgram::fromDesc(const FragmentProgramDesc& desc)
    {
        for (const FragmentProgramBinary& b : desc.binaries)
        {
            bool ok = b.data != nullptr && b.size > 0 && b.float_offsets.size() == desc.float_count &&
                      b.inputs.size() == desc.input_count;
            for (std::uint32_t offset : b.float_offsets)
                ok = ok && offset + sizeof(float) <= b.uniform_bytes;
            if (!ok)
            {
                std::fprintf(stderr,
                    "[campello_widgets] FragmentProgram '%s': a binary doesn't match its uniforms; "
                    "regenerate it with campello_widgets_add_fragment_program()\n",
                    desc.name.c_str());
                return nullptr;
            }
        }
        for (const FragmentUniform& u : desc.uniforms)
        {
            if (u.first + u.count > desc.float_count)
            {
                std::fprintf(stderr, "[campello_widgets] FragmentProgram '%s': uniform '%s' out of range\n",
                             desc.name.c_str(), u.name.c_str());
                return nullptr;
            }
        }
        return std::shared_ptr<FragmentProgram>(new FragmentProgram(desc));
    }

    std::shared_ptr<FragmentShader> FragmentProgram::fragmentShader() const
    {
        return std::make_shared<FragmentShader>(shared_from_this());
    }

    const FragmentProgramBinary* FragmentProgram::binary(FragmentTarget target) const noexcept
    {
        for (const FragmentProgramBinary& b : desc_.binaries)
            if (b.target == target)
                return &b;
        return nullptr;
    }

    std::optional<std::size_t> FragmentProgram::floatIndex(std::string_view uniform, std::size_t component) const noexcept
    {
        for (const FragmentUniform& u : desc_.uniforms)
            if (u.name == uniform && component < u.count)
                return u.first + component;
        return std::nullopt;
    }

    FragmentShader::FragmentShader(std::shared_ptr<const FragmentProgram> program)
        : program_(std::move(program))
        , floats_(program_->uniformFloatCount(), 0.0f)
        , images_(program_->samplerCount())
    {
    }

    void FragmentShader::setFloat(std::size_t index, float value) noexcept
    {
        if (index < floats_.size())
            floats_[index] = value;
    }

    bool FragmentShader::setFloat(std::string_view uniform, float value, std::size_t component) noexcept
    {
        const auto index = program_->floatIndex(uniform, component);
        if (!index)
            return false;
        floats_[*index] = value;
        return true;
    }

    void FragmentShader::setImageSampler(std::size_t index, std::shared_ptr<campello_gpu::Texture> image)
    {
        if (index < images_.size())
            images_[index] = std::move(image);
    }

    float FragmentShader::getFloat(std::size_t index) const noexcept
    {
        return index < floats_.size() ? floats_[index] : 0.0f;
    }

    std::vector<std::uint8_t> FragmentShader::packUniforms(const FragmentProgramBinary& binary) const
    {
        std::vector<std::uint8_t> bytes(binary.uniform_bytes, 0);
        const std::size_t n = std::min(floats_.size(), binary.float_offsets.size());
        for (std::size_t i = 0; i < n; ++i)
            std::memcpy(bytes.data() + binary.float_offsets[i], &floats_[i], sizeof(float));
        return bytes;
    }

} // namespace systems::leal::campello_widgets
