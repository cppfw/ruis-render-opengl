/*
ruis-render-opengl - OpenGL renderer

Copyright (C) 2012-2024  Ivan Gagis <igagis@gmail.com>

This program is free software: you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation, either version 3 of the License, or
(at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program. If not, see <http://www.gnu.org/licenses/>.
*/

/* ================ LICENSE END ================ */

#include "context.hpp"

#include <array>

#include <utki/shared.hpp>

#include "frame_buffer.hpp"
#include "util.hpp"

using namespace ruis::render::opengl;

context::context(
	utki::shared_ref<ruis::render::native_window> native_window, //
	utki::shared_ref<const ruis::render::factory> factory
) :
	ruis::render::context(
		std::move(native_window), //
		std::move(factory), //
		// clang-format off
		{
			.initial_matrix = ruis::mat4()
				// OpenGL identity matrix:
				//   viewport edges: left = -1, right = 1, top = 1, bottom = -1
				//   z-axis away (near -> -1, far -> +1)
				.set_identity().scale(1, -1, 1).translate(-1, -1, -1).scale(2, 2, 2)
		} // clang-format on
	)
{
	this->apply([&]() {
		// On some platforms the default framebuffer is not 0, so because of this
		// check if default framebuffer value is saved or not everytime some
		// framebuffer is going to be bound and save the value if needed.

		// the old_fb variable is initialized via output argument, so no need to initialize
		// it here

		// NOLINTNEXTLINE(cppcoreguidelines-init-variables)
		GLint old_fb;
		glGetIntegerv(GL_FRAMEBUFFER_BINDING, &old_fb);
		this->default_framebuffer = GLuint(old_fb);

		glEnable(GL_CULL_FACE);
	});
}

utki::shared_ref<ruis::render::frame_buffer> context::make_framebuffer(
	std::shared_ptr<ruis::render::texture_2d> color, //
	std::shared_ptr<ruis::render::texture_depth> depth,
	std::shared_ptr<ruis::render::texture_stencil> stencil
)
{
	return utki::make_shared<frame_buffer>( //
		this->get_shared_ref(),
		std::move(color),
		std::move(depth),
		std::move(stencil)
	);
}

void context::set_framebuffer_internal(ruis::render::frame_buffer* fb)
{
	if (!fb) {
		glBindFramebuffer(GL_FRAMEBUFFER, this->default_framebuffer);
		assert_opengl_no_error();
		return;
	}

	utki::assert(dynamic_cast<frame_buffer*>(fb), SL);
	// NOLINTNEXTLINE(cppcoreguidelines-pro-type-static-cast-downcast)
	auto& ogl_fb = static_cast<frame_buffer&>(*fb);

	glBindFramebuffer(GL_FRAMEBUFFER, ogl_fb.fbo);
	assert_opengl_no_error();
}

void context::clear_framebuffer_color()
{
	// Default clear color is RGBA = (0, 0, 0, 0);
	glClear(GL_COLOR_BUFFER_BIT);
	assert_opengl_no_error();
}

void context::clear_framebuffer_depth()
{
	// Default clear depth value is 1, see glClearDepth()
	glClear(GL_DEPTH_BUFFER_BIT);
	assert_opengl_no_error();
}

void context::clear_framebuffer_stencil()
{
	// Default clear stencil value is 0, see glClearStencil()
	glClear(GL_STENCIL_BUFFER_BIT);
	assert_opengl_no_error();
}

r4::vector2<uint32_t> context::to_window_coords(const ruis::vec2& point) const
{
	// the window coordinate system is top-left origin (x right, y down):
	// framework top-left (NDC y = +1) maps to (0, 0). So y is flipped.
	auto vp = this->get_viewport();

	auto p = ruis::vec2(point.x() + 1, 1 - point.y());
	p /= 2;
	p.comp_multiply(vp.d.to<real>());
	p = max(p, ruis::vec2(0, 0));
	p = min(p, vp.d.to<real>());
	p = round(p);
	return p.to<uint32_t>() + vp.p;
}

bool context::is_scissor_enabled() const noexcept
{
	return glIsEnabled(GL_SCISSOR_TEST) ? true : false; // "? true : false" is to avoid warning under MSVC
}

void context::enable_scissor(bool enable)
{
	if (enable) {
		glEnable(GL_SCISSOR_TEST);
	} else {
		glDisable(GL_SCISSOR_TEST);
	}
}

r4::rectangle<uint32_t> context::get_scissor() const
{
	std::array<GLint, 4> osb{};
	glGetIntegerv(GL_SCISSOR_BOX, osb.data());

	// The scissor box may extend beyond the target: its origin may be
	// negative (or exceed the target extent) and width/height may be zero.
	// Intersect the box with the target rectangle to clamp it to the target's extent.
	const int total_width = int(this->effective_target_width());
	const int total_height = int(this->effective_target_height());
	auto rect = r4::rectangle<int>{osb[0], osb[1], osb[2], osb[3]}.intersection( //
		r4::rectangle<int>{0, 0, total_width, total_height} //
	);

	// OpenGL reports the scissor in bottom-left origin coordinates;
	// convert to the top-left origin convention used by the framework
	// by flipping only the origin's Y coordinate.
	rect.p.y() = total_height - rect.p.y() - rect.d.y();

	return rect.to<uint32_t>();
}

void context::set_scissor(const r4::rectangle<uint32_t>& r)
{
	// the given rectangle is in top-left origin coordinates (x right, y down);
	// convert to the bottom-left origin coordinates expected by glScissor().
	const int total_height = int(this->effective_target_height());
	const int y_gl = total_height - int(r.p.y()) - int(r.d.y());

	glScissor(
		GLint(r.p.x()), //
		GLint(y_gl), //
		GLint(r.d.x()),
		GLint(r.d.y())
	);
	assert_opengl_no_error();
}

r4::rectangle<uint32_t> context::get_viewport() const
{
	// the viewport is always stored in top-left origin coordinates
	return this->viewport;
}

uint32_t context::effective_target_width() const
{
	auto fb = this->get_framebuffer();
	if (fb) {
		return fb->dims().x();
	}
	return this->native_window.get().get_dims().x();
}

uint32_t context::effective_target_height() const
{
	auto fb = this->get_framebuffer();
	if (fb) {
		return fb->dims().y();
	}
	return this->native_window.get().get_dims().y();
}

void context::set_viewport(const r4::rectangle<uint32_t>& r)
{
	// store the viewport in top-left origin coordinates
	this->viewport = r;

	// OpenGL uses a bottom-left origin for glViewport(): the viewport's top-left
	// position is (r.p.x(), r.p.y()), so its bottom-left position is
	// (r.p.x(), effective_target_height - r.p.y() - r.d.y()).
	const uint32_t total_height = this->effective_target_height();
	const int y_gl = int(total_height) - int(r.p.y()) - int(r.d.y());

	glViewport(
		GLint(r.p.x()), //
		GLint(y_gl), //
		GLint(r.d.x()),
		GLint(r.d.y())
	);
	assert_opengl_no_error();
}

void context::enable_blend(bool enable)
{
	if (enable) {
		glEnable(GL_BLEND);
	} else {
		glDisable(GL_BLEND);
	}
}

namespace {

const std::array<GLenum, size_t(ruis::render::context::blend_factor::enum_size)> blend_func = {
	GL_ZERO,
	GL_ONE,
	GL_SRC_COLOR,
	GL_ONE_MINUS_SRC_COLOR,
	GL_DST_COLOR,
	GL_ONE_MINUS_DST_COLOR,
	GL_SRC_ALPHA,
	GL_ONE_MINUS_SRC_ALPHA,
	GL_DST_ALPHA,
	GL_ONE_MINUS_DST_ALPHA,
	GL_CONSTANT_COLOR,
	GL_ONE_MINUS_CONSTANT_COLOR,
	GL_CONSTANT_ALPHA,
	GL_ONE_MINUS_CONSTANT_ALPHA,
	GL_SRC_ALPHA_SATURATE
};

} // namespace

void context::set_blend_func(
	blend_factor src_color,
	blend_factor dst_color,
	blend_factor src_alpha,
	blend_factor dst_alpha
)
{
	glBlendFuncSeparate(
		// NOLINTNEXTLINE(cppcoreguidelines-pro-bounds-constant-array-index)
		blend_func[unsigned(src_color)],
		// NOLINTNEXTLINE(cppcoreguidelines-pro-bounds-constant-array-index)
		blend_func[unsigned(dst_color)],
		// NOLINTNEXTLINE(cppcoreguidelines-pro-bounds-constant-array-index)
		blend_func[unsigned(src_alpha)],
		// NOLINTNEXTLINE(cppcoreguidelines-pro-bounds-constant-array-index)
		blend_func[unsigned(dst_alpha)]
	);
}

bool context::is_depth_enabled() const noexcept
{
	return glIsEnabled(GL_DEPTH_TEST) ? true : false; // "? true : false" is to avoid warning under MSVC
}

void context::enable_depth(bool enable)
{
	if (enable) {
		glEnable(GL_DEPTH_TEST);
	} else {
		glDisable(GL_DEPTH_TEST);
	}
}
