#!/bin/sh
# Brings a disk with an older OctoOS up to date, and keeps your files on it:
#
#     ./update.sh octoos.img my-disk.img
#
# The first is the new OctoOS as it came, the second the disk from which you
# start yours. Shut that down first.
#
# New are then the kernel, the guide and all that /bin of the new one has.
# Elsewhere, such as in /examples and /web, files come that are missing, and
# those that nobody has changed since an older OctoOS brought them get their
# newest version. Links that Web has added to its first page come along. What no
# longer belongs to OctoOS goes, if nobody has changed it. All else stays as it
# is, /settings too. For who has changed what, versions.md5 has the checksums of
# all that has ever been brought; the new disk has it in /bin.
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

unset CDPATH                    # or cd may lead to somebody else's folders

[ $# = 2 ] ||
    fail "Type $0 octoos.img my-disk.img: first the new one, then yours."
for file in "$1" "$2"; do
    [ -f "$file" ] || fail "There is no file $file."
    [ -r "$file" ] || fail "You may not read $file."
done
name=$2
[ -w "$name" ] || fail "You may not write to $name."
command -v mcopy > /dev/null || fail "mcopy is missing here: install mtools."
# In QEMU there can be options, too.
[ "$QEMU" ] || for QEMU in qemu-system-i386 qemu-system-x86_64; do
    command -v $QEMU > /dev/null && break
done
command -v ${QEMU%% *} > /dev/null ||
    fail "QEMU is missing here. It tells whether $name is in use."
here=$PWD

case $1 in
/*) new=$1 ;;
*) new=$PWD/$1 ;;
esac
case $2 in
/*) disk=$2 ;;
*) disk=$PWD/$2 ;;
esac
while [ -h "$disk" ]; do        # it is another file that has to be replaced
    link=$(readlink "$disk")
    case $link in
    /*) disk=$link ;;
    *) disk=${disk%/*}/$link ;;
    esac
done

# What gets large is in a folder beside the disk: only within a folder can a
# file take the place of another in one step. All else is in the usual place.
tmp=$(mktemp -d) ||
    stay "There is no place for temporary files, so $name stays as it is."
dir=
trap 'trap "" HUP INT TERM; rm -rf "$tmp" ${dir:+"$dir"}' EXIT
trap 'exit 129' HUP
trap 'exit 130' INT
trap 'exit 143' TERM
dir=$(mktemp -d "$disk.XXXXXX") ||
    stay "Nothing can be written beside $name, so it stays as it is."

# In here "image" is the new OctoOS and "disk" the disk: mtools and QEMU can't
# have all letters in such names. "at" is the disk, or its copy from the first
# change on. "new" has all files of the new one, and "old" what the disk has
# under these names.
cd "$tmp" && tmp=$PWD && ln -s "$new" image && ln -s "$disk" disk &&
    ln -s "$dir" beside && mkdir new old ||
    stay "Nothing can be written in $tmp, so $name stays as it is."
at=disk

# mtools takes a FAT that uses the last cluster for damaged. With one that is,
# it may go round in circles, and doesn't even listen to Ctrl-C then.
export LC_ALL=C MTOOLS_SKIP_CHECK=1
ulimit -t 60                    # seconds of the processor for each command

full="There isn't enough room on this computer for a copy of $name and of \
what is on it, so it stays as it is."

# A command that writes. mcopy doesn't always end with an error if there is no
# room for a file, but it says so.
run() {
    said=$("$@" 2>&1)
    ended=$?
    case $said in
    *"No space"* | *uota* | *"File too large"*) stay "$full" ;;
    esac
    return $ended
}

sectors() {     # $3 of the disk $1, from $2 on
    dd if="$1" bs=512 skip=$2 count=$3 2> /dev/null
}

number() {      # the bytes of the disk $1 at $2, $3 of them, the lowest first
    set -- $(od -An -tu1 -j $2 -N $3 $1)
    echo $(($1 + 256 * (${2:-0} + 256 * (${3:-0} + 256 * ${4:-0}))))
}
# (No command here has two $(...): bash goes on if Ctrl-C comes while the first
# one runs. And no $((...)) has one: others end then, but don't tidy up.)

start=$((2048 * 512))           # of the filesystem

# ---- are these the right disks? ---------------------------------------------

# (mtools says nothing if the end of a disk is missing.)
run mcopy -s -n -i image@@1M '::*' new && [ -f new/bin/versions.md5 ] &&
    size=$(number image 458 4) &&
    [ $(wc -c < image) -ge $((start + 512 * size)) ] ||
    fail "$1 isn't OctoOS 1.0 or anything newer, or it is damaged."
# The boot sector leaves a mark there whenever it starts, each time another.
[ $(sectors image 2047 1 | tr -d '\0' | wc -c) -eq 0 ] ||
    fail "$1 has been started already. The first name has to be that of the" \
         "new OctoOS as it came, and the second that of your disk."
mark=$(sectors disk 2047 1 | cksum)

# An OctoOS that is running from the disk would not notice that it is replaced,
# and what it saves would be lost. QEMU doesn't start (and with -S it doesn't
# run anything) if another QEMU has the disk. If something else is wrong with
# it, that says nothing about the disk, so better leave that alone too. On a
# Mac, QEMU takes a disk that is in use, but there is an lsof. (What is in $QEMU
# may only be true in the folder where this has been started.)
is_free() {
    in_use=
    said=$(cd "$here" && echo quit |
           $QEMU -S -display none -serial none -monitor stdio \
               -drive format=raw,file="$tmp/disk" 2>&1) || case $said in
    *'" lock'*) in_use=yes ;;
    *) fail "$said" ;;
    esac
    [ "$(uname)" = Linux ] || ! lsof "$disk" > /dev/null 2>&1 || in_use=yes
    [ ! "$in_use" ] || fail "$name is in use: shut down that OctoOS first."
}
is_free

count_free() {                  # bytes
    listed=$(mdir -i $at@@1M :: 2>&1) &&
        free=$(printf '%s\n' "$listed" | tail -n 1 | tr -dc 0-9)
}

sectors disk 0 1 | grep -q OctoOS &&
    [ $(number disk 454 4) = 2048 ] && count_free ||
    fail "$name isn't a disk of OctoOS, or it is damaged."
cluster=$(number disk $((start + 13)) 1)
cluster=$((512 * cluster))

# ---- changing it ------------------------------------------------------------

# The new kernel comes along, and the boot sector without its end: there are
# the partition table, as a larger disk has another one, and a number that
# Windows gives to a disk.
copy_disk() {
    at=beside/copy
    run cp -p disk $at &&
        run dd if=image of=$at bs=440 count=1 conv=notrunc &&
        run dd if=image of=$at bs=512 skip=1 seek=1 count=2046 conv=notrunc ||
        stay "$name stays as it is. $said"
}

finish() {
    sync $at 2> /dev/null || sync       # which may take long
    is_free
    now=$(sectors disk 2047 1 | cksum)
    [ "$now" = "$mark" ] ||
        fail "$name has been started meanwhile, so it stays as it is. Do" \
             "this again."
    trap '' HUP INT TERM                # from here on it gets done
    mv -f $at "$disk" || stay "$name stays as it is."
}

# mtools believes what the disk says about itself, and could write to a place
# that belongs to one of your files. The new kernel looks at such a disk when it
# starts and repairs what can be repaired.
only_kernel() {
    copy_disk
    finish
    stay "$name is damaged, so only its kernel is new now. Start it once," \
         "which repairs what can be repaired, shut it down and do this again."
}

# Its two tables have to be the same, and no folder may be within itself: mdir
# comes to no end there until it runs out of something.
is_odd() {
    first=$(number disk $((start + 14)) 2)
    first=$((2048 + first))
    size=$(number disk $((start + 22)) 2)
    one=$(sectors disk $first $size | cksum)
    two=$(sectors disk $((first + size)) $size | cksum)
    [ "$one" = "$two" ] || [ $(number disk $((start + 16)) 1) != 2 ] || return 0
    { mdir -/ -b -i disk@@1M :: ; echo $? > ended ; } 2> /dev/null |
        head -n 100000 > /dev/null
    [ "$(cat ended)" -gt 128 ]
}

# All that is on the disk $1 gets to beside/all. It fails if something can't be
# read. (With all letters, a name can be too long for a file of this computer.
# In C it isn't, but then some names are the same.)
read_all() {
    for letters in C.UTF-8 C; do
        rm -rf beside/all
        mkdir beside/all
        run env LC_ALL=$letters mcopy -s -n -i $1@@1M '::*' beside/all &&
            return
    done
    return 1
}

# Before anything is changed: $1 is the name of a file, if it is one.
changed=
change() {
    changed="$changed${1:+ $1}"
    [ $at = disk ] || return 0
    size=$(wc -c < disk)
    need=$(((2 * size - free) / 1024 + 8000))
    # The number before the one with the %, if there is one.
    room=$(df -Pk beside/ |
           sed -n '2s/.* \([0-9][0-9]*\)  *[0-9]*% .*/\1/p')
    [ ${room:-$need} -ge $need ] || stay "$full"
    ! is_odd && read_all disk || only_kernel
    copy_disk
}

put() {         # new/$1, and see whether it is there
    change $1
    run mcopy -D o -i $at@@1M new/$1 ::$1 &&
        mcopy -i $at@@1M ::$1 - 2> /dev/null | cmp -s - new/$1
}

get() {         # from the disk to "old", if it is a file
    mkdir -p old/$(dirname $1)
    run mcopy -n -i disk@@1M ::$1 old/$1 && [ -f old/$1 ]
}

there() {
    mdir -i $at@@1M ::$1 > /dev/null 2>&1
}

kernel_of() {
    { dd if=$1 bs=440 count=1 2> /dev/null ; sectors $1 1 2046 ; } | cksum
}

one=$(kernel_of disk)
two=$(kernel_of image)
[ "$one" = "$two" ] || change

# ---- what no longer belongs to OctoOS ---------------------------------------

sum_of() {
    { md5sum 2> /dev/null || md5 -q; } < $1 | cut -c 1-32
}

# Is old/$1 as some OctoOS has brought it, apart from what "Keep This Page" in
# Web adds to its first page? "kept" has these lines then.
link='/^<li><a href="[^"]*">.*<\/a>$/'
is_ours() {
    plain=old/$1
    : > kept
    case $1 in
    web/guide.html) ;;          # the guide is never anybody's own
    *.html)
        plain=plain
        sed "$link d" old/$1 > plain && sed -n "$link p" old/$1 > kept ||
            stay "$full"
    esac
    sum=$(sum_of $plain)
    [ $1 = web/guide.html ] || grep -qxF "$sum  $1" new/bin/versions.md5
}

# This comes first, as it makes room.
for file in $(sed -n 's/^[0-9a-f]\{32\}  //p' new/bin/versions.md5 | sort -u)
do
    [ -e new/$file ] || ! get $file || ! is_ours $file || {
        change $file
        run mdel -i $at@@1M ::$file || only_kernel
    }
done

# ---- what always has to fit together ----------------------------------------

clusters() {
    size=$(cat $1 2> /dev/null | wc -c)
    echo $(((size + cluster - 1) / cluster))
}

in_the_way() {
    stay "On $name, /$1 is a $2, but OctoOS needs a $3 of that name. Start" \
         "yours, rename that, shut down and do this again."
}

! there bin || there bin/. || in_the_way bin file folder
# mcopy deletes the old file before it writes the new one. What gets smaller
# doesn't count, as it may come after one that gets larger.
late= missing=0 folder=0
for file in $(cd new && find bin -type f); do
    get $file && cmp -s new/$file old/$file && continue
    ! there $file/. || in_the_way $file folder file
    late="$late $file"
    more=$(clusters new/$file)
    less=$(clusters old/$file)
    [ $more -le $less ] || missing=$((missing + more - less))
    [ -f old/$file ] || folder=1        # it may have to grow
done
if [ "$late" ]; then
    count_free
    missing=$((missing + folder - free / cluster))
    [ $missing -le 0 ] ||
        stay "$name has $((missing * cluster / 1024)) KB too little room for" \
             "the new OctoOS, so the one on it stays as it is. Delete" \
             "something there, empty the trash, shut down and do this again."
    change
    there bin || run mmd -i $at@@1M ::bin
    for file in $late; do
        put $file || only_kernel
    done
fi

# ---- what may be somebody's own by now --------------------------------------

for file in $(cd new && find * -type f ! -path 'bin/*' ! -path settings); do
    folder=$(dirname $file)
    # Somebody may have a file of his own with that name.
    there $folder/. || ! there $folder || continue
    if get $file; then
        is_ours $file && [ $sum != $(sum_of new/$file) ] || continue
        if [ -s kept ]; then            # they belong into the first list
            { sed '/^<\/ul>/,$d' new/$file && cat kept &&
              sed -n '/^<\/ul>/,$p' new/$file ; } > page &&
                mv page new/$file || stay "$full"
        fi
    elif there $file; then
        continue
    fi
    change $file
    there $folder || run mmd -i $at@@1M ::$folder
    put $file || {
        say "There is no room for /$file on $name."
        rm new/$file
        [ ! -f old/$file ] ||
            { mv old/$file new/$file && put $file || only_kernel ; }
    }
done

# ---- the end ----------------------------------------------------------------

if [ $at = disk ]; then
    echo "$name has this OctoOS already."
    exit
fi

# The copy has to have all that is on the disk, and what has changed as "new"
# has it now, or not at all. It doesn't if two files were in the same place, for
# example. (FAT takes small and large letters for the same.)
list() {        # all files in beside/all, except for these
    (cd new && find . -type d)
    (cd beside/all && find . -type d && find . -type f "$@" -exec cksum {} +)
}
read_all $at || only_kernel
one=$(list | tr A-Z a-z | sort -u)
read_all disk || only_kernel
two=$({ list $([ ! "$changed" ] || printf ' ! -ipath ./%s' $changed)
        cd new && cksum $(printf ' ./%s' $changed) 2> /dev/null ; } |
      tr A-Z a-z | sort -u)
[ "$one" = "$two" ] || only_kernel
finish
echo "$name has the new OctoOS now, and your files are as they were."
