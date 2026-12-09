/* showpng <file.png> [cols] [rows]
 *
 * C++20 mirror of samples/c/showpng.c. Renders a PNG using the terminal
 * protocol chosen by auto-detection (TERMAGE_PROTOCOL env var, probe, or
 * environment scan), falling back to halfblock when detection fails, the
 * resolved protocol is NONE, or stdout is not a tty. Errors and the chosen
 * protocol go to stderr; image bytes go to stdout.
 *
 * Viewer layout: writes a fresh newline before drawing so the image starts
 * below existing content, then another newline after a successful flush so
 * the shell prompt lands below the image (not on top of it).
 */

#include <termage/termage.hpp>

#include <cstdlib>
#include <iostream>
#include <string>
#include <unistd.h>

static const char *ProtocolName(termage::Protocol protocol)
{
    switch (protocol)
    {
    case termage::Protocol::KittyGraphics:
        return "kitty-graphics";
    case termage::Protocol::Iterm2:
        return "iterm2";
    case termage::Protocol::Sixel:
        return "sixel";
    case termage::Protocol::Halfblock:
        return "halfblock";
    case termage::Protocol::Blockfit:
        return "blockfit";
    case termage::Protocol::DotCell:
        return "dot-cell";
    case termage::Protocol::None:
        return "none";
    }

    return "none";
}

int main(int argc, char **argv)
{
    if (argc < 2)
    {
        std::cerr << "usage: showpng <file.png> [cols] [rows]\n";
        return 1;
    }

    const char *path = argv[1];
    uint32_t cols = 40U;
    uint32_t rows = 0U;

    if (argc >= 3)
    {
        const long value = std::strtol(argv[2], nullptr, 10);

        if (value < 0)
        {
            std::cerr << "showpng: cols must be non-negative\n";
            return 1;
        }

        cols = static_cast<uint32_t>(value);
    }

    if (argc >= 4)
    {
        const long value = std::strtol(argv[3], nullptr, 10);

        if (value < 0)
        {
            std::cerr << "showpng: rows must be non-negative\n";
            return 1;
        }

        rows = static_cast<uint32_t>(value);
    }

    /* Presence check: empty TERMAGE_PROTOCOL="" still counts as set. */
    const char *envProtocol = std::getenv("TERMAGE_PROTOCOL");
    const char *source = "detected";
    termage::Protocol protocol = termage::Protocol::None;

    termage::Config config;
    /* ProtocolOverride defaults to None (0): auto-detect (TERMAGE_PROTOCOL
     * env var, probe, or environment scan). */
    config.WriteFd(STDOUT_FILENO);

    termage::Result<termage::Context> contextResult = termage::Context::Create(config);

    if (!contextResult.Ok())
    {
        std::cerr << "showpng: context create failed: "
                  << termage::StatusString(contextResult.GetStatus()) << '\n';
        return 1;
    }

    termage::Context context = std::move(contextResult).Value();

    const termage::Status detectStatus = context.Detect(STDOUT_FILENO);
    const termage::Result<termage::Protocol> protocolResult = context.GetProtocol();

    if (protocolResult.Ok())
    {
        protocol = protocolResult.Value();
    }

    /* Unified fallback/source rule (C/C++/Rust/Go):
     * - env set: honor resolved protocol; NONE → halfblock fallback.
     * - env unset: detect; fallback if detect failed, resolved NONE, or
     *   stdout is not a tty. Keep halfblock when it was genuinely detected. */
    if (protocol == termage::Protocol::None ||
        (envProtocol == nullptr &&
         (detectStatus != termage::Status::Ok || !isatty(STDOUT_FILENO))))
    {
        config.ProtocolOverride(termage::Protocol::Halfblock);

        termage::Result<termage::Context> fallbackResult =
            termage::Context::Create(config);

        if (!fallbackResult.Ok())
        {
            std::cerr << "showpng: context create failed: "
                      << termage::StatusString(fallbackResult.GetStatus())
                      << '\n';
            return 1;
        }

        context = std::move(fallbackResult).Value();
        protocol = termage::Protocol::Halfblock;
        source = "fallback";
    }
    else if (envProtocol != nullptr)
    {
        source = "TERMAGE_PROTOCOL";
    }

    std::cerr << "showpng: protocol: " << ProtocolName(protocol) << " ("
              << source << ")\n";

    termage::Result<termage::Image> imageResult = context.LoadPngFile(path);

    if (!imageResult.Ok())
    {
        std::cerr << "showpng: load failed: "
                  << termage::StatusString(imageResult.GetStatus()) << '\n';
        return 1;
    }

    termage::Image image = std::move(imageResult).Value();

    termage::Placement placement;
    placement.Cols(cols).Rows(rows).PreserveAspect(true);

    /* Fresh line below existing content before the image. */
    std::cout << '\n' << std::flush;

    const termage::Status drawStatus = context.Draw(image, placement);

    if (drawStatus != termage::Status::Ok)
    {
        std::cerr << "showpng: draw failed: " << termage::StatusString(drawStatus)
                  << '\n';
        return 1;
    }

    const termage::Status flushStatus = context.Flush();

    if (flushStatus != termage::Status::Ok)
    {
        std::cerr << "showpng: flush failed: "
                  << termage::StatusString(flushStatus) << '\n';
        return 1;
    }

    /* Leave the cursor below the image for the shell prompt. */
    std::cout << '\n' << std::flush;

    /* Viewer semantics: do NOT destroy the context on the success path.
     * ~Context() removes the Kitty IDs owned by this context and flushes the
     * cleanup to the terminal, which would erase the image we just drew. Like
     * `kitty +kitten icat`, the image must persist after we exit; Release()
     * leaks the C context and the OS reclaims it at process exit. The error
     * paths above still destroy the context — nothing was drawn yet, so the
     * cleanup is harmless there. */
    (void)context.Release();

    return 0;
}
