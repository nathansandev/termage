#ifndef TERMAGE_HPP
#define TERMAGE_HPP

/* termage — header-only C++20 binding over the frozen C ABI (termage.h).
 *
 * DStyle-Cpp + DStyle-Cpp-Ownership:
 *   - namespace termage
 *   - RAII move-only Context / Image
 *   - Status-bearing Result<T> (no exceptions across the C boundary)
 *   - enum class mirrors of ABI enums, pinned by static_assert
 *
 * Ownership:
 *   - Context owns the C termage_context; destructor calls destroy.
 *   - Image owns the C termage_image; destructor calls destroy.
 *   - Images are independent caller-owned handles and may outlive Context.
 *     A live Context is still required for drawing.
 *   - Animation owns the C termage_animation; it is bound to the Context that
 *     created it. The Context tracks bound animations and destroys them before
 *     its C handle, so wrapper destruction remains safe even if scope order is
 *     accidental. Explicit `Animation::Release()` transfers responsibility to
 *     the caller, who must destroy the C handle before its Context.
 *   - Never throw across the C ABI; all failures surface as Status / Result.
 *
 * Layout: this umbrella includes the focused module headers under
 * bindings/cpp/include/termage/. Public consumers keep
 * `#include <termage/termage.hpp>` with `-I bindings/cpp/include`.
 */

#include <termage/abi.hpp>
#include <termage/result.hpp>
#include <termage/types.hpp>
#include <termage/config.hpp>
#include <termage/placement.hpp>
#include <termage/image.hpp>
#include <termage/animation.hpp>
#include <termage/context.hpp>

#endif /* TERMAGE_HPP */
