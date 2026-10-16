#include "Bot/BotCredentials.hpp"

namespace sylphie::bot {

std::string Session::describe() const {
    std::string text = username;
    text += " (";
    text += serverHost;
    text += ':';
    text += std::to_string(serverPort);
    text += ')';
    return text;
}

} // namespace sylphie::bot
