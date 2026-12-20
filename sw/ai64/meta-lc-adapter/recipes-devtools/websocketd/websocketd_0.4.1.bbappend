# Upstream renamed its master branch to main; the pinned SRCREV is on main
SRC_URI:remove = "git://${GO_IMPORT}.git;protocol=https;branch=master;destsuffix=src/${GO_IMPORT}"
SRC_URI:prepend = "git://${GO_IMPORT}.git;protocol=https;branch=main;destsuffix=src/${GO_IMPORT} "
