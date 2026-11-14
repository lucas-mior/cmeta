# Prompt
Implement the first item of the list below, then remove it from the list.  For
every check implemented, also add a corresponding guideline to one of
cbase/c-format.md or cbase/c-guidelines.md, if not already there.

1. Add a check prohibiting variable names that are more than 5 "underscore
   namespaces" deep. Only apply for lower case variables, not other kinds of
   identifiers like functions and macros. Example:
   ```c
   // bad (5 underscores, 6 names)
   int32 system_subsystem_variable_name_long_long;
   ```

1. Add a check prohibiting function names that are more than 9 "underscore
   namespaces" deep. Only apply for lower case functions, not other kinds of
   identifiers like variables and macros. Example:
   ```c
   // bad (8 underscores, 9 names)
   static void system_subsystem_variable_name_long_long_much_more_yet(void);
   ```

2. Add a check prohibiting accessing members 6 levels deep or more (be it
   pointers (`->`) or direct members (`.`). Change the structs layouts or use
   aliases. Example:
   ```c
   // bad 
   int32 x = top_level->med_level.low.lower->value.x;
   ```

3. Add a check prohibiting combining members depth + namespaces depth of final
   identifier to be 7 or more. Change the variable name. If necessary, change
   the structs layouts and/or use aliases as well. Example:
   ```c
   // bad
   int32 value = top_level->med_level.low.value_name_space_long;
   ```
