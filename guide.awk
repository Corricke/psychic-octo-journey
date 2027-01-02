# Makes the page that OctoOS shows from GUIDE.md, so that there is one text:
#
#     awk -f guide.awk GUIDE.md > guide.html
#
# It knows the Markdown that is used there, and no more: headings, paragraphs,
# lists, tables, programs, links, **bold**, *slanted* and `code`. The headings
# get the names that GitHub gives them, so links within the text work in both
# places. If there are no such links before the first chapter, a list of the
# chapters goes there. test_guide.py compares the two texts.
#
# Web has no slanted letters, so what is slanted is bold here. And a table
# whose first column would take half of the window becomes a list of terms.

function plain(s) {             # as it has to be written in HTML
    gsub(/&/, "\\&amp;", s)
    gsub(/</, "\\&lt;", s)
    gsub(/>/, "\\&gt;", s)
    return s
}

# What is on the disk is found from /web, where this page is, and the other
# files where they are kept.
function target(s) {
    if (s ~ /^#/ || s ~ /^[a-z]+:/)
        return s
    if (s ~ /^examples\//)
        return "../" s
    if (s ~ /^web\//)
        return substr(s, 5)
    return "https://github.com/Corricke/psychic-octo-journey/blob/main/" s
}

# The marks within a paragraph, from the left to the right.
function inline(s,    out, c, n, i, mark, code, bold, slanted, after) {
    while (match(s, /[`\\*[]/)) {
        out = out plain(substr(s, 1, RSTART - 1))
        c = substr(s, RSTART, 1)
        s = substr(s, RSTART + 1)
        if (c == "\\" && s ~ /^[^A-Za-z0-9 ]/) {
            out = out plain(substr(s, 1, 1))
            s = substr(s, 2)
        } else if (c == "`") {
            mark = c
            while (substr(s, 1, 1) == "`") {
                mark = mark "`"
                s = substr(s, 2)
            }
            n = index(s, mark)
            code = substr(s, 1, n - 1)
            if (mark != c)                      # there are spaces around it
                code = substr(code, 2, n - 3)
            out = out "<code>" plain(code) "</code>"
            s = substr(s, n + length(mark))
        } else if (c == "*" && substr(s, 1, 1) == "*") {
            bold = !bold
            out = out (bold ? "<b>" : "</b>")
            s = substr(s, 2)
        } else if (c == "*" && (slanted || s !~ /^ /)) {
            slanted = !slanted
            out = out (slanted ? "<b>" : "</b>")
        } else if (c == "[" && (i = index(s, "](")) > 0 &&
                   substr(s, 1, i - 1) !~ /[][]/) {
            # The address goes before the text, which can have marks, too.
            after = substr(s, i + 2)
            n = index(after, ")")
            out = out "<a href=\"" plain(target(substr(after, 1, n - 1))) "\">"
            s = substr(s, 1, i - 1) LINK_END substr(after, n + 1)
        } else {
            out = out plain(c)
        }
    }
    s = out plain(s)
    gsub(LINK_END, "</a>", s)
    return s
}

# What is between two blocks has been read: write it.
function flush() {
    if (text != "")
        print open inline(text)
    text = ""
    open = "<p>"
}

function end_table() {
    if (in_table)
        print (in_table == 1 ? "</table>" : "</dl>")
    in_table = 0
}

function end_lists(depth) {     # all that are deeper than this
    flush()
    end_table()
    while (lists > depth)
        print "</" kind[lists--] ">"
}

function split_row(s) {         # into cells, and how many there are
    gsub(/\\[|]/, BAR, s)
    sub(/^ *[|] */, "", s)
    sub(/ *[|] *$/, "", s)
    return split(s, cells, / *[|] */)
}

function row(s, heading,    i, n, out, all) {
    n = split_row(s)
    for (i = 1; i <= n; i++) {
        gsub(BAR, "|", cells[i])
        all = all cells[i]
        out = out (in_table == 2 ? i == 1 ? "<dt>" : "<dd>" : \
                   heading ? "<th>" : "<td>") \
              (heading && in_table == 2 && cells[i] != "" \
               ? "<b>" inline(cells[i]) "</b>" : inline(cells[i]))
    }
    if (all != "")
        print (in_table == 1 ? "<tr>" : "") out
}

# The table that begins at line i: 1 for a table, or 2 for a list of terms.
function kind_of_table(i,    wide) {
    for (; line[i] ~ /^ *[|]/; i++) {
        if (split_row(line[i]) > 2)
            return 1
        gsub(/`/, "", cells[1])
        if (length(cells[1]) > 28)
            wide = 1
    }
    return 1 + wide
}

# GitHub leaves out all signs but these, and numbers what there is already.
function name_of(s) {
    s = tolower(s)
    gsub(/[^a-z0-9 _-]/, "", s)
    gsub(/ /, "-", s)
    if (names[s]++)
        s = s "-" (names[s] - 1)
    return s
}

BEGIN {
    LINK_END = "\001"           # no text has these
    BAR = "\002"
    open = "<p>"
}

{
    sub(/\r$/, "")
    line[NR] = $0
}

END {
    print "<!DOCTYPE html>"
    print "<meta charset=\"utf-8\">"
    for (i = 1; i <= NR; i++) {
        s = line[i]
        match(s, /^ */)
        indent = RLENGTH
        if (s ~ /^ *```/) {                     # a program
            flush()
            end_table()
            if (!indent)
                end_lists(0)
            printf "<pre>"
            for (i++; i <= NR && line[i] !~ /^ *```/; i++)
                print plain(substr(line[i], indent + 1))
            print "</pre>"
        } else if (s == "") {
            flush()
            end_table()
            blank = 1
            continue
        } else if (s ~ /^#+ /) {
            end_lists(0)
            n = index(s, " ") - 1
            s = substr(s, n + 2)
            if (!titled++)
                print "<title>" plain(s) "</title>"
            if (n == 2 && !chapters++ && !has_links) {
                print "<ul>"
                for (j = i; j <= NR; j++) {
                    if (line[j] ~ /^ *```/)
                        in_program = !in_program
                    if (!in_program && line[j] ~ /^## /)
                        print "<li><a href=\"#" name_of(substr(line[j], 4)) \
                              "\">" inline(substr(line[j], 4)) "</a>"
                }
                print "</ul>"
                split("", names)
            }
            print "<h" n " id=\"" name_of(s) "\">" inline(s) "</h" n ">"
        } else if (s ~ /^ *[|]/) {
            flush()
            heading = !in_table
            if (heading) {
                in_table = kind_of_table(i)
                print (in_table == 1 ? "<table>" : "<dl>")
            }
            if (s !~ /^ *[|][-| :]+$/ || s ~ /^[| ]*$/)
                row(s, heading)
        } else if (s ~ /^ *(-|[0-9]+[.]) / &&
                   (text == "" || lists || s ~ /^ *(-|1[.])/)) {
            flush()
            end_table()
            sort = s ~ /^ *-/ ? "ul" : "ol"
            while (lists && (indent < left[lists] ||
                             indent < inner[lists] && sort != kind[lists]))
                print "</" kind[lists--] ">"
            if (!lists || indent >= inner[lists]) {
                left[++lists] = indent
                kind[lists] = sort
                print "<" sort ">"
            }
            # So far to the right its text begins, and deeper lists lie.
            match(s, /^ *[^ ]+ +/)
            inner[lists] = RLENGTH
            open = "<li>"
            text = substr(s, RLENGTH + 1)
        } else {
            if (blank)
                while (lists && indent < inner[lists])
                    print "</" kind[lists--] ">"
            text = text (text == "" ? "" : " ") substr(s, indent + 1)
        }
        if (!chapters && s ~ /\]\(#/)
            has_links = 1
        blank = 0
    }
    end_lists(0)
}
