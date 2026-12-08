// vpx_dynamic.cpp - the libvpx entry points vpx.cpp (VP8 video capture) calls, bound at run time to the system's libvpx.
// The repository carries libvpx's headers and Windows binaries but not its sources, so non-Windows builds find the
// library the way a user installed it: the first call looks for libvpx.so.* and, with it present, forwards to it.
// The library's ABI check in vpx_codec_enc_init_ver (the header's VPX_ENCODER_ABI_VERSION against the installed one)
// refuses a library whose structures differ from these headers; capture then reports the failure and stops.
//
// vpx_codec_vp8_cx_algo is an object in libvpx whose address names the VP8 encoder. Here it is a placeholder object; the
// two calls that take an interface substitute the library's own vpx_codec_vp8_cx() when handed that address.
#include <vpx/vp8cx.h>
#include <vpx/vpx_encoder.h>

#include <dlfcn.h>

#include <mutex>

// The interface type is opaque (incomplete), so the placeholder is a byte array that takes over the exported symbol name.
extern "C" {
char bo1_vpx_vp8_cx_placeholder[8] __asm__("vpx_codec_vp8_cx_algo") = {};
}

namespace
{
struct VpxApi
{
    vpx_codec_err_t (*destroy)(vpx_codec_ctx_t *) = nullptr;
    vpx_codec_err_t (*enc_config_default)(vpx_codec_iface_t *, vpx_codec_enc_cfg_t *, unsigned int) = nullptr;
    vpx_codec_err_t (*enc_init_ver)(vpx_codec_ctx_t *, vpx_codec_iface_t *, const vpx_codec_enc_cfg_t *, vpx_codec_flags_t, int) = nullptr;
    vpx_codec_err_t (*encode)(vpx_codec_ctx_t *, const vpx_image_t *, vpx_codec_pts_t, unsigned long, vpx_enc_frame_flags_t,
                              unsigned long) = nullptr;
    const vpx_codec_cx_pkt_t *(*get_cx_data)(vpx_codec_ctx_t *, vpx_codec_iter_t *) = nullptr;
    vpx_codec_iface_t *(*vp8_cx)(void) = nullptr;
    vpx_image_t *(*img_alloc)(vpx_image_t *, vpx_img_fmt_t, unsigned int, unsigned int, unsigned int) = nullptr;
    void (*img_free)(vpx_image_t *) = nullptr;
    bool loaded = false;
};

VpxApi g_vpx;
std::once_flag g_once;

template <class Fn>
void Bind(void *lib, const char *name, Fn &fn)
{
    fn = reinterpret_cast<Fn>(dlsym(lib, name));
}

const VpxApi &Api()
{
    std::call_once(g_once, [] {
        void *lib = nullptr;
        for (const char *name : {"libvpx.so.12", "libvpx.so.11", "libvpx.so.10", "libvpx.so.9", "libvpx.so.8", "libvpx.so.7",
                                 "libvpx.so.6", "libvpx.so.5", "libvpx.so"})
            if ((lib = dlopen(name, RTLD_NOW | RTLD_LOCAL)))
                break;
        if (!lib)
            return;
        Bind(lib, "vpx_codec_destroy", g_vpx.destroy);
        Bind(lib, "vpx_codec_enc_config_default", g_vpx.enc_config_default);
        Bind(lib, "vpx_codec_enc_init_ver", g_vpx.enc_init_ver);
        Bind(lib, "vpx_codec_encode", g_vpx.encode);
        Bind(lib, "vpx_codec_get_cx_data", g_vpx.get_cx_data);
        Bind(lib, "vpx_codec_vp8_cx", g_vpx.vp8_cx);
        Bind(lib, "vpx_img_alloc", g_vpx.img_alloc);
        Bind(lib, "vpx_img_free", g_vpx.img_free);
        g_vpx.loaded = g_vpx.destroy && g_vpx.enc_config_default && g_vpx.enc_init_ver && g_vpx.encode && g_vpx.get_cx_data &&
                       g_vpx.vp8_cx && g_vpx.img_alloc && g_vpx.img_free;
    });
    return g_vpx;
}

vpx_codec_iface_t *Resolve(const VpxApi &api, vpx_codec_iface_t *iface)
{
    return iface == reinterpret_cast<vpx_codec_iface_t *>(bo1_vpx_vp8_cx_placeholder) ? api.vp8_cx() : iface;
}
} // namespace

extern "C" {

vpx_codec_err_t vpx_codec_destroy(vpx_codec_ctx_t *ctx)
{
    const VpxApi &api = Api();
    return api.loaded ? api.destroy(ctx) : VPX_CODEC_ERROR;
}

vpx_codec_err_t vpx_codec_enc_config_default(vpx_codec_iface_t *iface, vpx_codec_enc_cfg_t *cfg, unsigned int usage)
{
    const VpxApi &api = Api();
    return api.loaded ? api.enc_config_default(Resolve(api, iface), cfg, usage) : VPX_CODEC_ERROR;
}

vpx_codec_err_t vpx_codec_enc_init_ver(vpx_codec_ctx_t *ctx, vpx_codec_iface_t *iface, const vpx_codec_enc_cfg_t *cfg,
                                       vpx_codec_flags_t flags, int ver)
{
    const VpxApi &api = Api();
    return api.loaded ? api.enc_init_ver(ctx, Resolve(api, iface), cfg, flags, ver) : VPX_CODEC_ERROR;
}

vpx_codec_err_t vpx_codec_encode(vpx_codec_ctx_t *ctx, const vpx_image_t *img, vpx_codec_pts_t pts, unsigned long duration,
                                 vpx_enc_frame_flags_t flags, unsigned long deadline)
{
    const VpxApi &api = Api();
    return api.loaded ? api.encode(ctx, img, pts, duration, flags, deadline) : VPX_CODEC_ERROR;
}

const vpx_codec_cx_pkt_t *vpx_codec_get_cx_data(vpx_codec_ctx_t *ctx, vpx_codec_iter_t *iter)
{
    const VpxApi &api = Api();
    return api.loaded ? api.get_cx_data(ctx, iter) : nullptr;
}

vpx_image_t *vpx_img_alloc(vpx_image_t *img, vpx_img_fmt_t fmt, unsigned int d_w, unsigned int d_h, unsigned int align)
{
    const VpxApi &api = Api();
    return api.loaded ? api.img_alloc(img, fmt, d_w, d_h, align) : nullptr;
}

void vpx_img_free(vpx_image_t *img)
{
    const VpxApi &api = Api();
    if (api.loaded)
        api.img_free(img);
}

} // extern "C"
