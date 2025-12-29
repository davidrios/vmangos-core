/*
 * Copyright (C) 2005-2011 MaNGOS <http://getmangos.com/>
 * Copyright (C) 2009-2011 MaNGOSZero <https://github.com/mangos/zero>
 * Copyright (C) 2011-2016 Nostalrius <https://nostalrius.org>
 * Copyright (C) 2016-2017 Elysium Project <https://github.com/elysium-project>
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
 */

// \addtogroup mangosd
// @{
// \file

#include "CliRunnable.h"
#include "Common.h"
#include "Config/Config.h"
#include "Database/DatabaseEnv.h"
#include "Util.h"
#include "World.h"

void utf8print(void* /*arg*/, const char* str)
{
#if PLATFORM == PLATFORM_WINDOWS
    std::wstring wtemp_buf;
    std::string temp_buf(str);

    if (!Utf8toWStr(temp_buf, wtemp_buf, 6000))
        return;

    // Guarantee null termination
    if (!temp_buf.empty())
    {
        wtemp_buf.push_back('\0');
        temp_buf.resize(wtemp_buf.size());
        CharToOemBuffW(&wtemp_buf[0], &temp_buf[0], wtemp_buf.size());
    }

    printf("%s", temp_buf.c_str());
#else
    printf("%s", str);
#endif
}

void commandFinished(void*, bool /*sucess*/)
{
    printf("mangos>");
    fflush(stdout);
}

// @}

#ifdef linux
// Non-blocking keypress detector, when return pressed, return 1, else always return 0
int kb_hit_return()
{
    struct timeval tv;
    fd_set fds;
    tv.tv_sec = 0;
    tv.tv_usec = 0;
    FD_ZERO(&fds);
    FD_SET(STDIN_FILENO, &fds);
    select(STDIN_FILENO + 1, &fds, nullptr, nullptr, &tv);
    return FD_ISSET(STDIN_FILENO, &fds);
}
#endif

#ifdef HAVE_READLINE
#include <readline/history.h>
#include <readline/readline.h>
#include <sstream>
#include <vector>
#include "Chat/Chat.h"

static ChatCommand* g_CurrentCompletionTable = nullptr;
static ChatCommand* g_LastMatchedCommand = nullptr;

static void cli_process_line(char* line)
{
    if (!line)
        return;

    // strip trailing whitespace and newline
    std::string command(line);
    if (command.empty())
        return;

    // Add to history
    add_history(line);

    // Queue command
    sWorld.QueueCliCommand(new CliCommandHolder(0, SEC_CONSOLE, nullptr, command.c_str(), &utf8print, &commandFinished));
    free(line);
}

static char* cli_command_generator(const char* text, int state)
{
    static int list_index, len;

    if (!state)
    {
        list_index = 0;
        len = strlen(text);
    }

    if (!g_CurrentCompletionTable)
        return nullptr;

    const char* name;
    while ((name = g_CurrentCompletionTable[list_index].Name))
    {
        ChatCommand const& cmd = g_CurrentCompletionTable[list_index];
        list_index++;

        if (cmd.AllowConsole && strncmp(name, text, len) == 0)
        {
            return strdup(name);
        }
    }

    return nullptr;
}

static ChatCommand* GetCommandTableForContext(const char* text, int start)
{
    // Make a copy of the line up to 'start' to get the "parent" commands
    // rl_line_buffer is a specialized readline variable containing the current line
    if (start < 0 || start > (int)strlen(rl_line_buffer))
    {
        g_LastMatchedCommand = nullptr;
        return ChatHandler::GetCommandTablePublic();
    }

    std::string context(rl_line_buffer, start);

    // Tokenize by spaces
    std::stringstream ss(context);
    std::string token;
    std::vector<std::string> tokens;
    while (ss >> token)
        tokens.push_back(token);

    ChatCommand* table = ChatHandler::GetCommandTablePublic();
    g_LastMatchedCommand = nullptr;

    for (const auto& w : tokens)
    {
        bool found = false;
        // Search for the word in the current table
        for (int i = 0; table[i].Name != nullptr; ++i)
        {
            if (strcmp(table[i].Name, w.c_str()) == 0) // Exact match required for traversal
            {
                g_LastMatchedCommand = &table[i];
                if (table[i].ChildCommands)
                {
                    table = table[i].ChildCommands;
                    found = true;
                }
                else
                {
                    // Found command but no children, stop descending
                    // This means we are trying to complete arguments for a command that has no subcommands
                    return nullptr;
                }
                break;
            }
        }

        // If a token in the path is not found, we can't offer valid completions
        if (!found)
        {
            g_LastMatchedCommand = nullptr;
            return nullptr;
        }
    }

    return table;
}

static char** cli_attempted_completion_function(const char* text, int start, int end)
{
    // Calculate the table to be used by the generator
    g_CurrentCompletionTable = GetCommandTableForContext(text, start);

    if (g_CurrentCompletionTable == nullptr && g_LastMatchedCommand != nullptr)
    {
        std::string autoHelp = GetAutoGeneratedHelp(g_LastMatchedCommand->Handler);
        std::string help;

        if (autoHelp.find("Arguments:") != std::string::npos)
            help = autoHelp;
        else if (!g_LastMatchedCommand->Help.empty())
            help = g_LastMatchedCommand->Help;
        else
            help = autoHelp;

        if (!help.empty())
        {
            // If the help string starts with "Arguments:", it's likely auto-generated
            // In this case, the first line is the arguments, and subsequent lines are metadata (e.g. Defined in: ...)
            // We want to show ONLY the first line (arguments)
            if (help.find("Arguments:") == 0)
            {
                size_t newline = help.find('\n');
                if (newline != std::string::npos)
                    help = help.substr(0, newline);
            }
            else
            {
                // For manual help strings (Description\nSyntax), we typically want the syntax (second line)
                size_t newline = help.find('\n');
                if (newline != std::string::npos)
                    help = help.substr(newline + 1); // Get content after first newline
            }

            // Clean up any remaining trailing newlines or "Defined in" if it leaked through (sanity check)
            size_t double_newline = help.find('\n');
            if (double_newline != std::string::npos)
                help = help.substr(0, double_newline);

            printf("\n%s\n", help.c_str());
            rl_on_new_line();
            rl_redisplay();
        }
    }

    // Don't fall back to filename completion
    rl_attempted_completion_over = 1;
    return rl_completion_matches(text, cli_command_generator);
}
#endif

// %Thread start
void CliRunnable::operator()()
{
    // Init new SQL thread for the world database (one connection call enough)
    WorldDatabase.ThreadStart(); // let thread do safe mySQL requests

#ifdef HAVE_READLINE
    rl_attempted_completion_function = cli_attempted_completion_function;

    // Display the list of available CLI functions then beep
    if (sConfig.GetBoolDefault("BeepAtStart", true))
        printf("\a");

    rl_callback_handler_install("mangos>", cli_process_line);
#else
    char commandbuf[256];

    // Display the list of available CLI functions then beep
    if (sConfig.GetBoolDefault("BeepAtStart", true))
        printf("\a"); // \a = Alert

    // print this here the first time
    // later it will be printed after command queue updates
    printf("\nmangos>");
#endif

    // As long as the World is running (no World::m_stopEvent), get the command line and handle it
    while (!World::IsStopped())
    {
#ifdef HAVE_READLINE
        fd_set rfds;
        struct timeval tv;
        tv.tv_sec = 0;
        tv.tv_usec = 100000; // 100ms

        FD_ZERO(&rfds);
        FD_SET(STDIN_FILENO, &rfds);

        int retval = select(STDIN_FILENO + 1, &rfds, nullptr, nullptr, &tv);

        if (retval == -1)
        {
            if (errno == EINTR)
                continue;
            World::StopNow(SHUTDOWN_EXIT_CODE);
            break;
        }

        if (retval > 0)
        {
            if (FD_ISSET(STDIN_FILENO, &rfds))
            {
                rl_callback_read_char();
            }
        }
#else
        fflush(stdout);
#ifdef linux
        while (!kb_hit_return() && !World::IsStopped())
            // With this, we limit CLI to 10commands/second
            usleep(100);
        if (World::IsStopped())
            break;
#endif

#ifndef WIN32

        int retval;
        do
        {
            fd_set rfds;
            struct timeval tv;
            tv.tv_sec = 1;
            tv.tv_usec = 0;

            FD_ZERO(&rfds);
            FD_SET(0, &rfds);

            retval = select(1, &rfds, nullptr, nullptr, &tv);
        }
        while (!retval);

        if (retval == -1)
        {
            World::StopNow(SHUTDOWN_EXIT_CODE);
            break;
        }
#endif

        char* command_str = fgets(commandbuf, sizeof(commandbuf), stdin);
        if (command_str != nullptr)
        {
            for (int x = 0; command_str[x]; x++)
                if (command_str[x] == '\r' || command_str[x] == '\n')
                {
                    command_str[x] = 0;
                    break;
                }


            if (!*command_str)
            {
                printf("mangos>");
                continue;
            }

            std::string command;
            if (!consoleToUtf8(command_str, command)) // convert from console encoding to utf8
            {
                printf("mangos>");
                continue;
            }

            sWorld.QueueCliCommand(new CliCommandHolder(0, SEC_CONSOLE, nullptr, command.c_str(), &utf8print, &commandFinished));
        }
        else if (feof(stdin))
        {
            World::StopNow(SHUTDOWN_EXIT_CODE);
        }
#endif
    }

#ifdef HAVE_READLINE
    rl_callback_handler_remove();
#endif

    // End the database thread
    WorldDatabase.ThreadEnd(); // free mySQL thread resources
}
