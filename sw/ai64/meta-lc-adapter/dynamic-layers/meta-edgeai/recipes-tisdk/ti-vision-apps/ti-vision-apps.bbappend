# The edgeai brand makes meta-edgeai fetch the 11.01 nonsafety vision apps. We build the J721E 11.02 ones instead,
# at REL.PSDK.ANALYTICS.11.02.02.06, the release our RTOS SDK build and its DSP/R5F firmware match
# (ti-edgeai-firmware.bbappend). TI has no manifest for .06, so ours (sw/ai64/manifests) lives in a local git
# repository made by sw/ai64/make-manifest-repo.sh; local.conf names it:
#     LC_AI64_MANIFEST_REPO = "/path/to/psdk_repo_manifests_lc.git"

python () {
    if 'edgeai' in d.getVar('DISTROOVERRIDES').split(':') and not d.getVar('LC_AI64_MANIFEST_REPO'):
        raise bb.parse.SkipRecipe('set LC_AI64_MANIFEST_REPO in local.conf to the repository made by sw/ai64/make-manifest-repo.sh (sw/ai64/README.md)')
}

SRC_URI:edgeai = "repo://${LC_AI64_MANIFEST_REPO};protocol=file;branch=main;manifest=vision_apps_yocto_lc_11.02.02.06.xml"

# The 11.02 J7 vision apps build the surround-view 3D renderer, which includes nlohmann/json and stb_image;
# meta-edgeai adds these two only for the adas brand.
DEPENDS:append = " nlohmann-json stb"
