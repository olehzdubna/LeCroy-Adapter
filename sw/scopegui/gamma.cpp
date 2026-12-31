// The gamma table of the display output (docs/20 §7), through the device that Qt's eglfs has open: DRM's own ioctls, no libdrm
#include "gamma.h"

#include <QDebug>
#include <QGuiApplication>

#ifdef HAVE_QPA		// Qt's private headers, CMakeLists.txt
#include <cerrno>
#include <cmath>
#include <vector>

#include <drm/drm.h>
#include <qpa/qplatformnativeinterface.h>
#include <sys/ioctl.h>

static bool drmCall(int fd, unsigned long req, void *arg)
{
	int rv;

	do
		rv = ioctl(fd, req, arg);
	while (rv != 0 && (errno == EINTR || errno == EAGAIN));
	return rv == 0;
}

bool screenGamma(int brightness, int contrast)
{
	QPlatformNativeInterface *qpa = QGuiApplication::platformNativeInterface();
	struct drm_mode_crtc crtc = {};
	struct drm_mode_crtc_lut lut = {};
	int fd;

	if (qpa == nullptr || QGuiApplication::platformName() != "eglfs")
		return false;
	fd = int(qintptr(qpa->nativeResourceForIntegration("dri_fd")));
	crtc.crtc_id = __u32(quintptr(qpa->nativeResourceForScreen("dri_crtcid", QGuiApplication::primaryScreen())));
	if (fd <= 0 || crtc.crtc_id == 0 || !drmCall(fd, DRM_IOCTL_MODE_GETCRTC, &crtc) || crtc.gamma_size < 2)
		return false;

	std::vector<__u16> t(crtc.gamma_size);
	const double power = std::exp2(contrast / 50.0 - 1);

	for (size_t i = 0; i < t.size(); i++)
		t[i] = __u16(std::lround(655.35 * brightness * std::pow(double(i) / double(t.size() - 1), power)));
	lut.crtc_id = crtc.crtc_id;
	lut.gamma_size = crtc.gamma_size;
	lut.red = lut.green = lut.blue = __u64(quintptr(t.data()));
	if (!drmCall(fd, DRM_IOCTL_MODE_SETGAMMA, &lut)) {
		qWarning("screen: the gamma table cannot be set: %s", qPrintable(qt_error_string(errno)));
		return false;
	}
	qInfo("screen: brightness %d %%, contrast %d %% in the gamma table", brightness, contrast);
	return true;
}
#else
bool screenGamma(int, int)
{
	return false;
}
#endif
