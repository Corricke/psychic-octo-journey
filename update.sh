#!/bin/sh
# Brings a disk with an older OctoOS up to date, and keeps your files on it:
#
#     ./update.sh octoos.img my-disk.img
#
# The first is the new OctoOS as it came, the second the disk from which you
# start yours. Shut that down first.
#
# New are then the kernel, README.md and all that /bin of the new one has. In
# the other folders, such as /examples and /web, files come that are missing,
# and those that nobody has changed since an older OctoOS brought them get
# their newest version. Links that Web has added to its first page come along.
# What no longer belongs to OctoOS goes, if nobody has changed it. All else
# stays as it is, /settings too. For who has changed what, versions.md5 has the
# checksums of all that has ever been brought; the new disk has it in /bin.
#
# All of this is done to a copy, which takes the place of the disk in one step
# at the end. So whatever happens, the disk is either as it was or ready.
#
# It ends with 0 if the disk is up to date, with 1 if it can't be looked after
# now, and with 2 if it can't be brought up to date, or not yet, but can be
# started. It needs mtools and QEMU, and is written for any sh.

say() {
    printf '%s\n' "$*" >&2
}

fail() {
    say "$*"
    exit 1
}

stay() {
    say "$*"
    exit 2
}

[ $# = 2 ] ||
    fail "Type $0 octoos.img my-disk.img: first the new one, then yours."
for file in "$1" "$2"; do
    [ -f "$file" ] || fail "There is no file $file."
done
name=$2
command -v mcopy > /dev/null || fail "mcopy is missing here: install mtools."
# In QEMU there can be options, too.
[ "$QEMU" ] || for QEMU in qemu-system-i386 qemu-system-x86_64; do
    command -v $QEMU > /dev/null && break
done
command -v ${QEMU%% *} > /dev/null ||
    fail "QEMU is missing here. It tells whether $name is in use."

absolute() {
    case $1 in
    /*) printf '%s\n' "$1" ;;
    *) printf '%s\n' "$PWD/$1" ;;
    esac
}

new=$(absolute "$1")
disk=$(absolute "$2")
while [ -h "$disk" ]; do        # it is another file that has to be replaced
    link=$(readlink "$disk")
    case $link in
    /*) disk=$link ;;
    *) disk=${disk%/*}/$link ;;
    esac
done

# Only within a folder can a file take the place of another in one step.
dir=$(mktemp -d "$disk.XXXXXX") ||
    stay "Nothing can be written beside $name, so it stays as it is."
trap 'rm -rf "$dir"' EXIT
trap 'exit 129' HUP
trap 'exit 130' INT
trap 'exit 143' TERM
cd "$dir" || exit 1

# In here "image" is the new OctoOS and "disk" the disk: mtools and QEMU can't
# have all letters in such names. "at" is the disk, or its copy from the first
# change on. "new" has all files of the new one, and "old" what the disk has
# under these names.
ln -s "$new" image
ln -s "$disk" disk
at=disk
mkdir new old

# mtools takes a FAT that uses the last cluster for damaged.
export LC_ALL=C MTOOLS_SKIP_CHECK=1

sectors() {     # $3 of the disk $1, from $2 on
    dd if="$1" bs=512 skip="$2" count="$3" 2> /dev/null
}

number() {      # the bytes of the disk $1 at $2, $3 of them, the lowest first
    set -- $(od -An -tu1 -j $2 -N $3 $1)
    echo $(($1 + 256 * (${2:-0} + 256 * (${3:-0} + 256 * ${4:-0}))))
}

start=$((2048 * 512))           # of the filesystem

# ---- are these the right disks? ---------------------------------------------

# (mtools says nothing if the end of a disk is missing.)
mcopy -s -n -i image@@1M '::*' new 2> /dev/null &&
    [ -f new/bin/versions.md5 ] &&
    [ $(wc -c < image) -ge $((start + 512 * $(number image 458 4))) ] ||
    fail "$1 isn't OctoOS 1.0 or anything newer, or it is damaged."
# The boot sector leaves a mark there whenever it starts.
[ "$(sectors image 2047 1 | tr -d '\0' | wc -c)" -eq 0 ] ||
    fail "$1 has been started already. The first name has to be that of the" \
         "new OctoOS as it came, and the second that of your disk."

# An OctoOS that is running from the disk would not notice that it is replaced,
# and what it saves would be lost. QEMU doesn't start (and with -S it doesn't
# run anything) if another QEMU has the disk. If something else is wrong with
# it, that says nothing about the disk, so better leave that alone too. On a
# Mac, QEMU takes a disk that is in use, but there is an lsof.
is_free() {
    in_use=
    said=$(echo quit | $QEMU -S -display none -serial none -monitor stdio \
               -drive format=raw,file=disk 2>&1) || case $said in
    *'" lock'*) in_use=yes ;;
    *) fail "$said" ;;
    esac
    [ "$(uname)" = Linux ] || ! lsof "$disk" > /dev/null 2>&1 || in_use=yes
    [ ! "$in_use" ] || fail "$name is in use: shut down that OctoOS first."
}
is_free

sectors disk 0 1 | grep -q OctoOS &&
    [ $(number disk 454 4) = 2048 ] &&
    mdir -i disk@@1M :: > /dev/null 2>&1 ||
    fail "$name isn't a disk of OctoOS, or it is damaged."
cluster=$((512 * $(number disk $((start + 13)) 1)))

# ---- changing it ------------------------------------------------------------

# Without the partition table, as a larger disk has another one.
put_kernel() {
    dd if=image of=copy bs=446 count=1 conv=notrunc 2> /dev/null &&
        dd if=image of=copy bs=512 skip=1 seek=1 count=2046 conv=notrunc \
            2> /dev/null || stay "So $name stays as it is."
}

finish() {
    is_free
    sync copy 2> /dev/null || sync
    mv -f copy "$disk" || stay "So $name stays as it is."
}

# mtools believes what the disk says about itself, and could write to a place
# that belongs to one of your files. The new kernel looks at such a disk when it
# starts and repairs what can be repaired.
only_kernel() {
    cp -p disk copy || stay "So $name stays as it is."
    put_kernel
    finish
    stay "$name is damaged, so only its kernel is new now. Start it once," \
         "which repairs what can be repaired, shut it down and do this again."
}

# Its two tables have to be the same, and no folder may be within itself: mdir
# comes to no end there until it runs out of something.
is_damaged() {
    first=$((2048 + $(number disk $((start + 14)) 2)))
    size=$(number disk $((start + 22)) 2)
    sectors disk $first $size > table
    if [ $(number disk $((start + 16)) 1) = 2 ] &&
            ! sectors disk $((first + size)) $size | cmp -s - table; then
        return 0
    fi
    { mdir -/ -b -i disk@@1M :: ; echo $? > ended ; } 2> /dev/null |
        head -n 100000 > /dev/null
    [ $(cat ended) -gt 128 ]
}

# Before anything is changed: $1 is the name of a file, if it is one.
changed=
change() {
    changed="$changed $1"
    [ $at = disk ] || return 0
    ! is_damaged || only_kernel
    cp -p disk copy || stay "So $name stays as it is."
    at=copy
}

put() {         # the file $1 as $2, and see whether it is there
    change "$2"
    mcopy -D o -i $at@@1M "$1" "::$2" &&
        mcopy -i $at@@1M "::$2" - | cmp -s - "$1"
}

get() {         # from the disk to "old"
    mkdir -p "old/$(dirname "$1")"
    mcopy -n -i disk@@1M "::$1" "old/$1" 2> /dev/null
}

there() {
    mdir -i $at@@1M "::$1" > /dev/null 2>&1
}

# ---- what always has to fit together ----------------------------------------

kernel() {
    dd if="$1" bs=446 count=1 2> /dev/null
    sectors "$1" 1 2046
}

kernel image > kernel
if ! kernel disk | cmp -s - kernel; then
    change
    put_kernel
fi

clusters() {
    echo $((($(cat "$1" 2> /dev/null | wc -c) + cluster - 1) / cluster))
}

# mcopy deletes the old file before it writes the new one. What gets smaller
# doesn't count, as it may come after one that gets larger.
late= missing=0
for file in $(cd new && find README.md bin -type f 2> /dev/null); do
    get $file
    cmp -s new/$file old/$file && continue
    late="$late $file"
    more=$(($(clusters new/$file) - $(clusters old/$file)))
    [ $more -le 0 ] || missing=$((missing + more))
done
if [ "$late" ]; then
    free=$(mdir -i disk@@1M :: | tail -n 2 | tr -dc 0-9)
    missing=$((missing - free / cluster))
    [ $missing -le 0 ] ||
        stay "$name has $((missing * cluster / 1024)) KB too little room for" \
             "the new OctoOS, so the one on it stays as it is. Delete" \
             "something there, empty the trash, shut down and do this again."
    change
    there bin || mmd -i $at@@1M ::bin
    for file in $late; do
        put new/$file $file || stay "So $name stays as it is."
    done
fi

# ---- what may be somebody's own by now --------------------------------------

sum_of() {
    { md5sum 2> /dev/null || md5 -q; } < "$1" | cut -c 1-32
}

# Is old/$1 as some OctoOS has brought it, apart from what "Keep This Page" in
# Web adds to its first page? "kept" has these lines then.
link='/^<li><a href="[^"]*">.*<\/a>$/'
is_ours() {
    cp old/$1 plain
    : > kept
    case $1 in
    *.html)
        sed "$link d" old/$1 > plain
        sed -n "$link p" old/$1 > kept
    esac
    sum=$(sum_of plain)
    grep -qxF "$sum  $1" new/bin/versions.md5
}

for folder in $(cd new && find * -type d ! -name bin); do
    # Even if it isn't a folder any more.
    there $folder/. || ! there $folder || continue
    for file in $(cd new && find $folder -type f); do
        from=new/$file
        if get $file; then
            is_ours $file && [ $sum != $(sum_of new/$file) ] || continue
            if [ -s kept ]; then        # they belong into the first list
                from=page
                sed '/^<\/ul>/,$d' new/$file > page
                cat kept >> page
                sed -n '/^<\/ul>/,$p' new/$file >> page
            fi
        elif there $file; then
            continue
        fi
        change $file
        there $folder || mmd -i $at@@1M ::$folder
        put $from $file || {
            say "There is no room for /$file on $name."
            [ ! -f old/$file ] || put old/$file $file ||
                stay "So $name stays as it is."
        }
    done
done

for file in $(sed -n 's/^[0-9a-f]\{32\}  //p' new/bin/versions.md5 | sort -u)
do
    [ -e new/$file ] || ! get $file || ! is_ours $file || {
        change $file
        mdel -i $at@@1M ::$file
    }
done

# ---- the end ----------------------------------------------------------------

if [ $at = disk ]; then
    echo "$name has this OctoOS already."
    exit
fi

# Is all else on the copy as it was? It couldn't be if two files of the disk
# were in the same place.
rest() {
    mkdir all
    LC_ALL=C.UTF-8 mcopy -s -n -i $1@@1M '::*' all 2> said
    ! grep -q 'No space\|quota\|too large' said ||
        stay "There isn't enough room on this computer to check what is on" \
             "$name, so it stays as it is."
    (
        cd all && mkdir -p $(cd ../new && find * -type d) 2> /dev/null
        rm -f $changed
        find . -type d
        find . -type f -exec cksum {} +
    ) | sort
    rm -rf all
}

rest disk > before
rest copy > after
cmp -s before after || only_kernel
finish
echo "$name has the new OctoOS now, and your files are as they were."
