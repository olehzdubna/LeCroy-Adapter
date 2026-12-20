FILESEXTRAPATHS:prepend := "${THISDIR}/${PN}:"

# The 11.02 TIDL stack (ti-tidl) ships TI's ONNX Runtime 1.23, which has a key/value interface for the TIDL
# provider options, and its sessions with the TIDL provider must run without graph optimisation. meta-edgeai's
# inferer (d06b07d, also the newest on git.ti.com) predates both. Same two patches as the MO-62A layer of the
# BeagleY-AI build, which runs on the same inferer commit and the same ONNX Runtime.
SRC_URI:append = " \
    file://0001-onnx-TIDL-provider-options-of-ONNX-Runtime-1.23.patch \
    file://0002-onnx-no-graph-optimisation-with-ONNX-Runtime-1.23.patch \
"
