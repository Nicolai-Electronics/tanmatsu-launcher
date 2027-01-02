#pragma once

// The projects of a category (NULL: all), searched for query (NULL or "": not searched; typing searches too)
void menu_repository_client(char* category, char const* query);

// Install the update of every installed app that has a newer version in the repository, without the project list
void menu_repository_update_apps(void);
