# The DSP/R5F firmware comes from our own build of the J721E RTOS SDK (edgeai variant, vision_apps_eaik)
# instead of TI's prebuilt psdk_fw repository, so that it matches the vision apps and TIDL we build against.
#
# local.conf names the folder that holds j721e/vision_apps_eaik/vx_app_rtos_linux_*.out
# (the SDK's psdk_fw folder after its firmware build, or a copy of it):
#     LC_AI64_FW_ROOT = "/path/to/psdk_fw"

python () {
    if not d.getVar('LC_AI64_FW_ROOT'):
        raise bb.parse.SkipRecipe('set LC_AI64_FW_ROOT in local.conf to the folder holding j721e/vision_apps_eaik (sw/ai64/README.md)')
}

FILESEXTRAPATHS:prepend = "${LC_AI64_FW_ROOT}:"
SRC_URI = "file://${PLAT_SFX}/vision_apps_eaik;subdir=fw"
S = "${WORKDIR}/fw"

# Our build also has the second MAIN R5F pair (R5FSS1)
FW_LIST:j721e = "${MCU_2_0_FW} ${MCU_2_1_FW} ${MCU_3_0_FW} ${MCU_3_1_FW} ${C66_1_FW} ${C66_2_FW} ${C7X_1_FW}"

ALTERNATIVE:${PN}:j721e += "j7-main-r5f1_0-fw j7-main-r5f1_1-fw j7-main-r5f1_0-fw-sec j7-main-r5f1_1-fw-sec"
ALTERNATIVE_LINK_NAME[j7-main-r5f1_0-fw] = "${nonarch_base_libdir}/firmware/j7-main-r5f1_0-fw"
ALTERNATIVE_LINK_NAME[j7-main-r5f1_1-fw] = "${nonarch_base_libdir}/firmware/j7-main-r5f1_1-fw"
ALTERNATIVE_LINK_NAME[j7-main-r5f1_0-fw-sec] = "${nonarch_base_libdir}/firmware/j7-main-r5f1_0-fw-sec"
ALTERNATIVE_LINK_NAME[j7-main-r5f1_1-fw-sec] = "${nonarch_base_libdir}/firmware/j7-main-r5f1_1-fw-sec"
ALTERNATIVE_TARGET[j7-main-r5f1_0-fw] = "${INSTALL_FW_DIR}/${MCU_3_0_FW}"
ALTERNATIVE_TARGET[j7-main-r5f1_1-fw] = "${INSTALL_FW_DIR}/${MCU_3_1_FW}"
ALTERNATIVE_TARGET[j7-main-r5f1_0-fw-sec] = "${INSTALL_FW_DIR}/${MCU_3_0_FW}.signed"
ALTERNATIVE_TARGET[j7-main-r5f1_1-fw-sec] = "${INSTALL_FW_DIR}/${MCU_3_1_FW}.signed"
