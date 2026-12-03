Choose versions of software packages.

A version is `major.minor.patch` with optional `-pre` and `+build`. The three numbers have no leading zeros and up to 30 digits. `pre` is a list of one or more parts joined by dots, each made of letters, digits and `-`, not empty; a part of digits only has no leading zeros. `build` is the same, but leading zeros are fine.

Order: by major, minor and patch as numbers. A version with `pre` is lower than the same version without. Two `pre` lists are compared part by part: two parts of digits only as numbers, a part of digits only is lower than any other, other parts by ASCII order; if all parts are equal, the shorter list is lower. `build` does not matter for the order.

A range is a list of alternatives joined by `||` (spaces around it do not matter). An alternative is a list of conditions separated by spaces, all of which must hold; an empty alternative means `*`. A condition is an optional operator (spaces after it do not matter) and a partial version, or a hyphen range `a - b` (with a space on both sides of the hyphen). A partial version is a version, optionally with `v` in front,
where parts can be missing from the right or be `x`, `X` or `*`; after such a part all others count as missing. `pre` and `build` are allowed only if all three numbers are there; `build` is ignored.

- no operator or `=`: a full version means exactly this version; `1.2` means >=1.2.0 <1.3.0-0, `1` means >=1.0.0 <2.0.0-0, missing major means everything.
- `>=1.2` means >=1.2.0; `<1.2` means <1.2.0-0; `>1.2` means >=1.3.0; `<=1.2` means <1.3.0-0; in the same way with only a major number. With a full version the operators mean what they say. With missing major, `>` and `<` hold for nothing, `>=` and `<=` for everything.
- `~1.2.3` means >=1.2.3 <1.3.0-0; `~1.2` the same as `1.2`; `~1` the same as `1`. `~1.2.3-b` means >=1.2.3-b <1.3.0-0.
- `^1.2.3` means >=1.2.3 <2.0.0-0; `^0.2.3` >=0.2.3 <0.3.0-0; `^0.0.3` >=0.0.3 <0.0.4-0; `^1.2` >=1.2.0 <2.0.0-0; `^0.0` >=0.0.0 <0.1.0-0; `^0` >=0.0.0 <1.0.0-0; `^0.2` >=0.2.0 <0.3.0-0. With `pre`: `^1.2.3-b` starts at >=1.2.3-b. `~` and `^` with missing major mean everything.
- `a - b` means >=a (missing parts are 0) and, if b is a full version, <=b, otherwise < the next version: `1.2 - 2.3` is >=1.2.0 <2.4.0-0, `- 2` in b is <3.0.0-0; a missing major of b means no upper limit, and a missing major of a no lower limit.

A version with `pre` fits an alternative only if the conditions hold and at least one condition of this alternative, as it is written (both ends of a hyphen range), has a `pre` and the same major, minor and patch as the version.

Input lines:

- `ADD name version [dep range; dep range; ...]` adds a version of a package, with what it needs (the name of the other package, a space, and the range up to the `;` or the end; spaces around `;` do not matter).
- `CMP a b` prints -1, 0 or 1. `SORT v v ...` prints the versions in ascending order (equal ones stay in order). `FIT range` followed by ` : v v ...` prints the versions that fit, in the order given, or `-`.
- `BEST name range` prints the highest added version of the package that fits, or `-`. Among equal versions (build) the one added last.
- `SOLVE name range; name range; ...` prints a choice of versions for all needed packages, as `name version` sorted by name (ASCII), joined with `, `; or `NONE`. Every package needed directly or through the chosen versions gets exactly one version, which must fit all ranges asked for by the question and by the chosen versions (also when packages need each other in a circle); packages that are not
  needed are not chosen. If there are several solutions: packages are decided one after the other, always the one with the smallest name (ASCII) that is needed by the question or by the packages decided so far and is not decided yet; for each, the highest version (among equal ones the one added last) that can be part of a solution, given the earlier decisions.

A line whose versions or ranges are not valid prints `BAD` (an ADD is then ignored and prints BAD; other ADDs print nothing). An unknown package has no versions. At most 1000 lines; at most 12 packages with at most 12 versions each; SOLVE must not take long.

Example input

    ADD app 1.0.0 lib ^1.2; log ~0.3.1
    ADD lib 1.2.0
    ADD lib 1.10.0-rc.1
    ADD lib 1.9.3 log 0.3.x
    ADD log 0.3.0
    ADD log 0.3.7+b2
    CMP 1.0.0-alpha.2 1.0.0-alpha.11
    FIT >1.2 <=1.10.0-rc.2 || 3 : 1.2.9 1.3.0 1.10.0-rc.1 1.9.0-a 3.4.5
    BEST lib ^1
    SOLVE app *

Example output

    -1
    1.3.0 1.10.0-rc.1 3.4.5
    1.9.3
    app 1.0.0, lib 1.9.3, log 0.3.7+b2
