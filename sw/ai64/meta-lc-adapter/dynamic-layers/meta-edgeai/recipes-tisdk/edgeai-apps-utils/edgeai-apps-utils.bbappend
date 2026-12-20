FILESEXTRAPATHS:prepend := "${THISDIR}/${PN}:"

# edgeai-gst-plugins (7b855af) calls dlPreProcess_GRAY8_image(), which TI added only on the am62ax_sdk branch
SRC_URI:append = " file://0001-dl_pre_proc-Add-GRAY8-image-preprocessing.patch"
