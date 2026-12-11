////////////////////////////////////////////////////////////
//
// SFML - Simple and Fast Multimedia Library
//
// This software is provided 'as-is', without any express or implied warranty.
// In no event will the authors be held liable for any damages arising from the use of this software.
//
// Permission is granted to anyone to use this software for any purpose,
// including commercial applications, and to alter it and redistribute it freely,
// subject to the following restrictions:
//
// 1. The origin of this software must not be misrepresented;
//    you must not claim that you wrote the original software.
//    If you use this software in a product, an acknowledgment
//    in the product documentation would be appreciated but is not required.
//
// 2. Altered source versions must be plainly marked as such,
//    and must not be misrepresented as being the original software.
//
// 3. This notice may not be removed or altered from any source distribution.
//
////////////////////////////////////////////////////////////

////////////////////////////////////////////////////////////
// Headers
////////////////////////////////////////////////////////////
#include <SFML/Network/IpAddress.hpp>
#include <SFML/Network/Sftp.hpp>

#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <cstddef>
#include <cstdint>


namespace
{
sf::Sftp::Result unsupportedSftp()
{
    return sf::Sftp::Result{sf::Sftp::Result::Value::Error, "SFML was built without SFTP support"};
}
} // namespace

namespace sf
{
struct Sftp::Impl
{
};

////////////////////////////////////////////////////////////
Sftp::Result::Result(Value value, std::string message) : m_value(value), m_message(std::move(message))
{
}


////////////////////////////////////////////////////////////
bool Sftp::Result::isOk() const
{
    return m_value == Value::Success;
}


////////////////////////////////////////////////////////////
Sftp::Result::Value Sftp::Result::getValue() const
{
    return m_value;
}


////////////////////////////////////////////////////////////
const std::string& Sftp::Result::getMessage() const
{
    return m_message;
}


////////////////////////////////////////////////////////////
Sftp::PathResult::PathResult(const Result& result, std::filesystem::path path) : Sftp::Result(result)
{
    if (isOk())
        m_path = std::move(path);
}


////////////////////////////////////////////////////////////
const std::filesystem::path& Sftp::PathResult::getPath() const
{
    return m_path;
}


////////////////////////////////////////////////////////////
Sftp::AttributesResult::AttributesResult(const Result& result, Attributes attributes) : Sftp::Result(result)
{
    if (isOk())
        m_attributes = std::move(attributes);
}


////////////////////////////////////////////////////////////
const Sftp::Attributes& Sftp::AttributesResult::getAttributes() const
{
    return m_attributes;
}


////////////////////////////////////////////////////////////
Sftp::ListingResult::ListingResult(const Result& result, std::vector<Attributes> listing) : Sftp::Result(result)
{
    if (isOk())
        m_listing = std::move(listing);
}


////////////////////////////////////////////////////////////
const std::vector<Sftp::Attributes>& Sftp::ListingResult::getListing() const
{
    return m_listing;
}


////////////////////////////////////////////////////////////
Sftp::Sftp() : m_impl(std::make_unique<Impl>())
{
}


////////////////////////////////////////////////////////////
Sftp::~Sftp() = default;


////////////////////////////////////////////////////////////
Sftp::Result Sftp::connect(IpAddress, unsigned short, const TimeoutWithPredicate&)
{
    return unsupportedSftp();
}


////////////////////////////////////////////////////////////
Sftp::Result Sftp::disconnect(const TimeoutWithPredicate&)
{
    return unsupportedSftp();
}


////////////////////////////////////////////////////////////
std::optional<Sftp::SessionInfo> Sftp::getSessionInfo() const
{
    return std::nullopt;
}


////////////////////////////////////////////////////////////
Sftp::Result Sftp::login(std::string_view, std::string_view, const TimeoutWithPredicate&)
{
    return unsupportedSftp();
}


////////////////////////////////////////////////////////////
Sftp::Result Sftp::login(std::string_view, const char*, std::size_t, const char*, std::size_t, const char*, const TimeoutWithPredicate&)
{
    return unsupportedSftp();
}


////////////////////////////////////////////////////////////
Sftp::Result Sftp::login(std::string_view, std::string_view, std::string_view, std::string_view, const TimeoutWithPredicate&)
{
    return unsupportedSftp();
}


////////////////////////////////////////////////////////////
Sftp::PathResult Sftp::resolvePath(const std::filesystem::path&, const TimeoutWithPredicate&)
{
    return {unsupportedSftp(), {}};
}


////////////////////////////////////////////////////////////
Sftp::PathResult Sftp::getWorkingDirectory(const TimeoutWithPredicate&)
{
    return {unsupportedSftp(), {}};
}


////////////////////////////////////////////////////////////
Sftp::AttributesResult Sftp::getAttributes(const std::filesystem::path&, bool, const TimeoutWithPredicate&)
{
    return {unsupportedSftp(), {}};
}


////////////////////////////////////////////////////////////
Sftp::ListingResult Sftp::getDirectoryListing(const std::filesystem::path&, const TimeoutWithPredicate&)
{
    return {unsupportedSftp(), {}};
}


////////////////////////////////////////////////////////////
Sftp::Result Sftp::createDirectory(const std::filesystem::path&, std::filesystem::perms, const TimeoutWithPredicate&)
{
    return unsupportedSftp();
}


////////////////////////////////////////////////////////////
Sftp::Result Sftp::deleteDirectory(const std::filesystem::path&, const TimeoutWithPredicate&)
{
    return unsupportedSftp();
}


////////////////////////////////////////////////////////////
Sftp::Result Sftp::rename(const std::filesystem::path&, const std::filesystem::path&, bool, const TimeoutWithPredicate&)
{
    return unsupportedSftp();
}


////////////////////////////////////////////////////////////
Sftp::Result Sftp::deleteFile(const std::filesystem::path&, const TimeoutWithPredicate&)
{
    return unsupportedSftp();
}


////////////////////////////////////////////////////////////
Sftp::Result Sftp::download(const std::filesystem::path&,
                            const std::function<bool(const void*, std::size_t)>&,
                            std::uint64_t,
                            const TimeoutWithPredicate&)
{
    return unsupportedSftp();
}


////////////////////////////////////////////////////////////
Sftp::Result Sftp::upload(const std::filesystem::path&,
                          const std::function<bool(void*, std::size_t&)>&,
                          std::filesystem::perms,
                          bool,
                          bool,
                          std::uint64_t,
                          const TimeoutWithPredicate&)
{
    return unsupportedSftp();
}

} // namespace sf
