# Prompt
Implement the first item of the list below, then remove it from the list.  For
every check implemented, also add a corresponding guideline to one of
cbase/c-format.md or cbase/c-guidelines.md, if not already there.

1. Add a check prohibiting indentation levels greater than 6. Techniques to use
   to get rid of deep nested blocks (in order of preference):
   - early `return`/`break`/`continue`
   - combine early `break` with `do { } while (0);` when common cleanup is
     needed.
   - use `goto` when jumping out of nested loops is needed.
   - outline the block to a separate function
     * Note: this means the rule prohibiting static functions that get called
       only a single time in the same file in which they are found must be
       relaxed, so that the function is allowed when its call if 5 indentation
       blocks deep or more.

2. Add a check prohibiting identifier names that are more than 4 "namespaces"
   deep: For instance:
   ```c
   // bad (4 underscores, 5 names)
   int32 system_subsystem_variable_name_long;
   ```

3. Add a check prohibiting accessing members 5 levels deep or more. Use aliases.
   ```c
   // bad 
   int32 value = top_level->med_level.low.lower->value;

   // good 
   MyStruct *s = top_level->med_level.low;
   int32 value = s->lower->value;
   ```

3. Add a check prohibiting combining members + namespaces deepth of final
   identifier to be 6 or more. Change the variable name
   ```c
   // bad
   int32 value = top_level->med_level.low.value_name_space;

   // good 
   int32 value = top_level->med_level.low.value;
   ```
