Fill in text templates.

The input is in sections. A line `=== data` starts the data, lines `=== part name` start a partial template, and `=== main` starts the main template; each section runs up to the next line starting with `=== ` or the end of the input. Data comes first, main last. The lines of a
section are its content: the content of a template is its lines, each with a newline character at its end. Text is UTF-8.

Data lines are `path = value`. A path is names joined by dots (names: letters, digits, `_`), and spaces around the `=` are required, exactly one on each side. A value is `"text"` with the escapes `\"`, `\\`, `\n`, a whole number (kept as written), `true`, `false`, `[]` (an empty list)
or `{}` (an empty object). A name that is a whole number 0, 1, 2, ... in a path whose first use comes in this order makes the thing before it a list: `items.0.name = "x"`, `items.1.name = "y"`. Data is always consistent.

Tags in templates:

- `{{name}}` prints a value with `&`, `<`, `>`, `"` and `'` written as `&amp; &lt; &gt; &quot; &#39;`. `{{{name}}}` and `{{& name}}` print it as it is.
- `{{#name}} ... {{/name}}` a section, `{{^name}} ... {{/name}}` an inverted section, `{{#each name}} ... {{/each}}` and `{{#if name}} ... {{else}} ... {{/if}}` (the else part is optional, also for each).
- `{{! comment }}`, also over several lines.
- `{{> part}}` inserts a partial.
- `{{=<% %>=}}` changes the two delimiters (here to `<%` and `%>`), up to the next change or the end of this template (a partial starts with `{{ }}`, and changes inside it do not last). New delimiters are 1 to 3 characters, without spaces, `=`. A change inside a section lasts after it. `{{{` works only while the delimiters are `{{ }}`.

Spaces and newlines inside a tag around the name and after the sign are ignored. Names can be paths with dots, `.` (the current thing), `@index` (number of the element, from 0), `@first`, `@last` (true or false) inside sections over a list and each, and any number of `../` in front of a path, `.` or `@...` (one context further out for each).

Looking up a path: the first name is searched in the current context, then in the one outside it, and so on; the rest of the path is followed from there, and if it is missing there the value is missing (no further search). With `../` the search starts further out. A context is made by each turn of a list section or each, and by a section (not if) over an
object, text, number or `true`. Only objects contain names. Outside all contexts there is the whole data. `@index`, `@first` and `@last` belong to the innermost list turn that is found going out from the current context (or from where `../` leads). Going out further than the whole data gives a missing value.

A value is empty if it is missing, `false`, `""`, `0` (also `-0` and `00`) or an empty list. `if` chooses its first part when the value is not empty. A section `#name` prints nothing for an empty value, runs once per element for a list, otherwise once with the value as context. An inverted section runs when the value is empty. `each` runs once per element of a list, or once per member of an object, in the order in which the
members first appear in the data, where `@key` is the member's name (for a list `@key` is the index); if there is nothing to run (also for values that are neither list nor object) the else part is used, without a new context.

Printing: text as it is, numbers as written, `true` or `false`, nothing for a missing value, a list as its printed elements joined with `,`, an object as `[object]`.

Lines with only a tag: if a line of a template contains only spaces and tabs besides one tag, and that tag is a section start or end, else, comment, partial or delimiter change, then the whole line, with its newline, is left out of the output (for a comment or other tag over several lines: if nothing but spaces and tabs is before it on its first line and after it on its last line). For such a partial the spaces and tabs before the tag are put
before every line of the partial that has any characters in it (in the partial's template text, before it is filled in); this adds up for partials in partials. The last line of the main template is treated like the others. A partial in the middle of a line is inserted as it is, with its newlines.

A partial sees the same contexts as the place where it is used. Partials can be recursive, at most 200 deep. A partial that does not exist is empty.

If the main template or a partial that is used has a tag that is not closed, a section that is not closed or closed in the wrong order or with another name (`/each` and `/if` close `#each` and `#if`), an else outside if and each or a second else, or an empty tag name, the whole output is `ERROR` (and nothing else). Sections must be closed in the same template.
A section that is named `each` or `if` without anything after it is an ordinary section over a value with this name. Templates of partials are only checked when they are used (so a partial in a part that is not run is not checked).

Example input

    === data
    title = "Tom & Co"
    items.0.name = "a<b"
    items.0.tags.0 = "x"
    items.0.tags.1 = "y"
    items.1.name = "plain"
    items.1.tags = []
    === part row
    * {{name}}{{#each tags}} {{@index}}:{{.}}/{{../name}}{{else}} none{{/each}}
    === main
    {{title}} {{{title}}}
    {{#items}}
      {{> row}}
    {{/items}}
    {{^missing}}end{{/missing}}

Example output

    Tom &amp; Co Tom & Co
      * a&lt;b 0:x/a&lt;b 1:y/a&lt;b
      * plain none
    end
