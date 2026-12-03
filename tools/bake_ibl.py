"""Bake SoftRender's diffuse, specular, and BRDF textures. Requires NumPy and Pillow."""

import argparse
import hashlib
import io
import math
import struct
import sys
import tempfile
import time
import zlib
from pathlib import Path

import numpy as np
from PIL import Image


FACES = ("posx", "negx", "posy", "negy", "posz", "negz")
FACE_ORDER = b"+X-X+Y-Y+Z-Z"
AXES = np.array([
    ((1, 0, 0), (0, 0, -1), (0, -1, 0)),
    ((-1, 0, 0), (0, 0, 1), (0, -1, 0)),
    ((0, 1, 0), (1, 0, 0), (0, 0, 1)),
    ((0, -1, 0), (1, 0, 0), (0, 0, -1)),
    ((0, 0, 1), (1, 0, 0), (0, -1, 0)),
    ((0, 0, -1), (-1, 0, 0), (0, -1, 0)),
], dtype=np.float32)

MAX_JPEG_BYTES = (1 << 31) - 1
MAX_SKY_SIZE = math.isqrt((MAX_JPEG_BYTES - 1) // 3)
SOURCE_SIZE = 256
DIFFUSE_SIZE, DIFFUSE_SAMPLES = 32, 256
SPECULAR_SIZE, SPECULAR_LEVELS, SPECULAR_SAMPLES = 128, 8, 128
BRDF_SIZE, BRDF_SAMPLES = 128, 256
PNG_SIGNATURE = b"\x89PNG\r\n\x1a\n"
BAKE_TAG = "SoftRenderBake"
BAKE_VERSION = b"png-rgb16-v1"


def srgb_to_linear(value):
    return np.where(value <= 0.04045, value / 12.92, ((value + 0.055) / 1.055) ** 2.4)


def read_faces(directory, decode):
    images = []
    source_hash = hashlib.sha256()
    size = None
    for name in FACES:
        path = directory / f"{name}.jpg"
        blob = path.read_bytes()
        if len(blob) > MAX_JPEG_BYTES:
            raise ValueError(f"{path}: JPEG exceeds {MAX_JPEG_BYTES} bytes")
        try:
            with Image.open(io.BytesIO(blob)) as image:
                width, height = image.size
                if image.format != "JPEG":
                    raise ValueError("expected JPEG")
                if width != height or not 0 < width <= MAX_SKY_SIZE:
                    raise ValueError(f"expected square dimensions in [1, {MAX_SKY_SIZE}]")
                if size is not None and width != size:
                    raise ValueError(f"expected {size}x{size}, got {width}x{height}")
                size = width
                if decode:
                    linear = srgb_to_linear(np.asarray(image.convert("RGB"), dtype=np.float32) / 255)
                    images.append(resize_linear(linear, min(size, SOURCE_SIZE)))
                else:
                    image.load()
        except (OSError, ValueError, Image.DecompressionBombError) as error:
            raise ValueError(f"{path}: {error}") from error
        source_hash.update(struct.pack("<I", len(blob)))
        source_hash.update(blob)
    return source_hash.digest(), images


def resize_linear(image, size):
    width = image.shape[0]
    if width == size:
        return image
    if width % size == 0:
        block = width // size
        return image.reshape(size, block, size, block, 3).mean(axis=(1, 3))
    return np.stack([
        np.asarray(Image.fromarray(image[..., channel]).resize((size, size), Image.Resampling.BOX))
        for channel in range(3)
    ], axis=-1)


def direction(face, s, t):
    axis = AXES[face]
    return axis[..., 0, :] + s[..., None] * axis[..., 1, :] + t[..., None] * axis[..., 2, :]


def project(directions):
    magnitudes = np.abs(directions)
    axis = 2 - np.argmax(magnitudes[..., ::-1], axis=-1)
    major = np.take_along_axis(directions, axis[..., None], axis=-1)[..., 0]
    face = axis * 2 + (major < 0)
    st = np.einsum("...ij,...j->...i", AXES[face, 1:], directions) / np.abs(major)[..., None]
    return face, st


def padded_cube(cube):
    size = cube.shape[1]
    y, x = np.meshgrid(np.arange(-1, size + 1), np.arange(-1, size + 1), indexing="ij")
    outside_x = (x < 0) | (x >= size)
    outside_y = (y < 0) | (y >= size)
    edges = outside_x ^ outside_y
    padded = np.empty((6, size + 2, size + 2, 3), dtype=np.float32)
    padded[:, 1:-1, 1:-1] = cube
    s, t = (2 * (x[edges] + 0.5) / size - 1).astype(np.float32), (
        2 * (y[edges] + 0.5) / size - 1).astype(np.float32)
    for face in range(6):
        neighbor, st = project(direction(face, s, t))
        coords = np.clip(((st * 0.5 + 0.5) * size).astype(np.intp), 0, size - 1)
        padded[face, edges] = cube[neighbor, coords[:, 1], coords[:, 0]]
    for y, inside_y in ((0, 1), (-1, -2)):
        for x, inside_x in ((0, 1), (-1, -2)):
            padded[:, y, x] = (
                padded[:, inside_y, inside_x] + padded[:, y, inside_x] + padded[:, inside_y, x]
            ) / 3
    return padded


def sample_cube(cube, face, st):
    pixel = (st * 0.5 + 0.5) * (cube.shape[1] - 2) + 0.5
    corner = pixel.astype(np.intp)
    x, y = np.moveaxis(corner, -1, 0)
    fraction = (pixel - corner).astype(np.float32)
    fx, fy = fraction[..., 0, None], fraction[..., 1, None]
    top = cube[face, y, x] * (1 - fx) + cube[face, y, x + 1] * fx
    bottom = cube[face, y + 1, x] * (1 - fx) + cube[face, y + 1, x + 1] * fx
    return top * (1 - fy) + bottom * fy


def sample_mips(mips, directions, lod):
    face, st = project(directions)
    lod = np.clip(lod, 0, len(mips) - 1)
    lower = lod.astype(np.intp)
    fraction = (lod - lower).astype(np.float32)
    samples = np.zeros_like(directions)
    for level, mip in enumerate(mips):
        weights = np.where(lower == level, 1 - fraction, np.where(lower + 1 == level, fraction, 0))
        active = weights > 0
        if np.any(active):
            samples[active] += sample_cube(mip, face[active], st[active]) * weights[active, None]
    return samples


def normalize(vectors):
    return vectors / np.linalg.norm(vectors, axis=-1, keepdims=True)


def cube_directions(size):
    st = (2 * (np.arange(size, dtype=np.float32) + 0.5) / size) - 1
    s, t = np.meshgrid(st, st)
    return normalize(direction(np.arange(6)[:, None, None], s, t)).reshape(-1, 3)


def hammersley(count):
    index = np.arange(count, dtype=np.uint32)
    reversed_bits = np.zeros_like(index)
    for bit in range((count - 1).bit_length()):
        reversed_bits |= ((index >> bit) & 1) << ((count - 1).bit_length() - 1 - bit)
    return index.astype(np.float32) / count, reversed_bits.astype(np.float32) / count


def orient(samples, normals):
    up = np.where(np.abs(normals[:, 2, None]) < 0.999, (0, 0, 1), (1, 0, 0)).astype(np.float32)
    tangent = normalize(np.cross(up, normals))
    bitangent = np.cross(normals, tangent)
    return (tangent[:, None, :] * samples[..., 0, None] +
            bitangent[:, None, :] * samples[..., 1, None] +
            normals[:, None, :] * samples[..., 2, None])


def bake_diffuse(source):
    u, v = hammersley(DIFFUSE_SAMPLES)
    phi = 2 * np.pi * u
    samples = np.stack((np.sqrt(v) * np.cos(phi), np.sqrt(v) * np.sin(phi), np.sqrt(1 - v)), axis=-1)
    return np.concatenate([
        sample_cube(source, *project(orient(samples, normals))).mean(axis=1)
        for normals in np.split(cube_directions(DIFFUSE_SIZE), 6)
    ])


def ggx_half_vectors(count, roughness):
    u, v = hammersley(count)
    alpha_squared = roughness ** 4
    cos_theta = np.sqrt((1 - v) / (1 + (alpha_squared - 1) * v))
    sin_theta = np.sqrt(np.maximum(1 - cos_theta ** 2, 0))
    phi = 2 * np.pi * u
    return np.stack((sin_theta * np.cos(phi), sin_theta * np.sin(phi), cos_theta), axis=-1)


def bake_specular(mips):
    source_size = mips[0].shape[1] - 2
    texel_solid_angle = 4 * np.pi / (6 * source_size ** 2)
    directions = cube_directions(SPECULAR_SIZE)
    source_level = min(max(0, int(math.log2(source_size / SPECULAR_SIZE))), len(mips) - 1)
    levels = [sample_cube(mips[source_level], *project(directions))]
    for level in range(1, SPECULAR_LEVELS):
        size = SPECULAR_SIZE >> level
        roughness = level / (SPECULAR_LEVELS - 1)
        half_vectors = ggx_half_vectors(SPECULAR_SAMPLES, roughness)
        n_dot_h = half_vectors[:, 2]
        local_light = 2 * n_dot_h[:, None] * half_vectors - (0, 0, 1)
        valid = local_light[:, 2] > 0
        local_light = local_light[valid].astype(np.float32)
        weights = local_light[:, 2, None]
        # V = N makes the reflected-direction GGX PDF equal to D/4.
        alpha_squared = roughness ** 4
        d = alpha_squared / (np.pi * (n_dot_h[valid] ** 2 * (alpha_squared - 1) + 1) ** 2)
        footprint = 1 / np.maximum(SPECULAR_SAMPLES * d * 0.25, 1e-8)
        lod = (0.5 * np.log2(footprint / texel_solid_angle)).astype(np.float32)
        directions = cube_directions(size)
        levels.append(np.concatenate([
            (sample_mips(mips, orient(local_light, batch), np.broadcast_to(lod, (len(batch), len(lod))))
             * weights).sum(axis=1) / weights.sum()
            for batch in np.array_split(directions, math.ceil(len(directions) / 1024))
        ]))
    return levels


def bake_brdf():
    n_dot_v = (np.arange(BRDF_SIZE, dtype=np.float32)[:, None] + 0.5) / BRDF_SIZE
    view = np.concatenate((np.sqrt(1 - n_dot_v ** 2), np.zeros_like(n_dot_v), n_dot_v), axis=-1)
    lut = np.empty((BRDF_SIZE, BRDF_SIZE, 2), dtype=np.float32)
    for row in range(BRDF_SIZE):
        roughness = (row + 0.5) / BRDF_SIZE
        half_vectors = ggx_half_vectors(BRDF_SAMPLES, roughness)
        v_dot_h = np.clip(np.einsum("ij,kj->ik", view, half_vectors), 0, 1)
        n_dot_h = half_vectors[:, 2]
        n_dot_l = np.clip(2 * v_dot_h * n_dot_h - n_dot_v, 0, 1)
        k = roughness ** 2 / 2
        # Cancel N·V analytically in the Schlick-Smith visibility term.
        geometry_l = n_dot_l / np.maximum(n_dot_l * (1 - k) + k, 1e-8)
        denominator = np.maximum(n_dot_h * (n_dot_v * (1 - k) + k), 1e-8)
        visibility = geometry_l * v_dot_h / denominator
        fresnel = (1 - v_dot_h) ** 5
        lut[row, :, 0] = ((1 - fresnel) * visibility).mean(axis=1)
        lut[row, :, 1] = (fresnel * visibility).mean(axis=1)
    return lut


def cube_atlas(texels, size):
    # Face tiles in row-major order: +X, -X, +Y / -Y, +Z, -Z.
    return texels.reshape(2, 3, size, size, 3).transpose(0, 2, 1, 3, 4).reshape(2 * size, 3 * size, 3)


def png_chunk(kind, data):
    chunk = kind + data
    return struct.pack(">I", len(data)) + chunk + struct.pack(">I", zlib.crc32(chunk))


def png_header(width, height):
    return PNG_SIGNATURE + png_chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 16, 2, 0, 0, 0))


def is_current(path, dimensions, bake_key):
    try:
        with path.open("rb") as asset:
            header = png_header(*dimensions)
            if asset.read(len(header)) != header:
                return False
            end = png_chunk(b"IEND", b"")
            asset.seek(-len(end), io.SEEK_END)
            if asset.read(len(end)) != end:
                return False
            asset.seek(0)
            with Image.open(asset) as image:
                if image.info.get(BAKE_TAG) != bake_key:
                    return False
                image.verify()
                return True
    except (OSError, SyntaxError, ValueError, Image.DecompressionBombError):
        return False


def write_png(path, bake_key, image):
    height, width, _ = image.shape
    pixels = np.rint(np.clip(image, 0, 1) * 65535).astype(">u2")
    # PNG RGB16 stores big-endian channels. Pillow only writes 8-bit RGB.
    rows = b"".join(b"\0" + row.tobytes() for row in pixels)
    metadata = BAKE_TAG.encode("ascii") + b"\0" + bake_key.encode("ascii")
    path.parent.mkdir(parents=True, exist_ok=True)
    temporary = None
    try:
        with tempfile.NamedTemporaryFile(dir=path.parent, suffix=".tmp", delete=False) as asset:
            temporary = Path(asset.name)
            asset.write(png_header(width, height))
            asset.write(png_chunk(b"tEXt", metadata))
            asset.write(png_chunk(b"IDAT", zlib.compress(rows)))
            asset.write(png_chunk(b"IEND", b""))
        temporary.replace(path)
    finally:
        if temporary is not None:
            temporary.unlink(missing_ok=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path, help="directory containing the six JPEG faces")
    parser.add_argument("--check", action="store_true", help="exit 1 if any IBL asset needs rebaking")
    options = parser.parse_args()
    start = time.perf_counter()
    try:
        source_hash, images = read_faces(options.directory, decode=not options.check)
        cube_settings = struct.pack("<6I", SOURCE_SIZE, DIFFUSE_SIZE, DIFFUSE_SAMPLES,
                                    SPECULAR_SIZE, SPECULAR_LEVELS, SPECULAR_SAMPLES)
        cube_key = hashlib.sha256(BAKE_VERSION + source_hash + FACE_ORDER + cube_settings).hexdigest()
        brdf_key = hashlib.sha256(BAKE_VERSION + struct.pack("<2I", BRDF_SIZE, BRDF_SAMPLES)).hexdigest()
        specular_sizes = [SPECULAR_SIZE >> level for level in range(SPECULAR_LEVELS)]
        assets = [(options.directory / "diffuse/irradiance.png", (3 * DIFFUSE_SIZE, 2 * DIFFUSE_SIZE), cube_key)]
        assets.extend((options.directory / f"specular/prefilter_{level}.png", (3 * size, 2 * size), cube_key)
                      for level, size in enumerate(specular_sizes))
        assets.append((options.directory / "brdf/lut.png", (BRDF_SIZE, BRDF_SIZE), brdf_key))
        if options.check:
            needs_bake = False
            for path, dimensions, bake_key in assets:
                current = is_current(path, dimensions, bake_key)
                print(f"{path}: {'up to date' if current else 'rebake required'}")
                needs_bake |= not current
            return int(needs_bake)

        source = np.stack(images)
        mips = [padded_cube(source)]
        while source.shape[1] > 1:
            source = np.stack([resize_linear(face, source.shape[1] // 2) for face in source])
            mips.append(padded_cube(source))
        diffuse = cube_atlas(bake_diffuse(mips[0]), DIFFUSE_SIZE)
        specular = [cube_atlas(texels, size) for texels, size in zip(bake_specular(mips), specular_sizes)]
        brdf = np.pad(bake_brdf(), ((0, 0), (0, 0), (0, 1)))
        for (path, dimensions, bake_key), image in zip(assets, (diffuse, *specular, brdf)):
            write_png(path, bake_key, image)
            print(f"{path}: {dimensions[0]}x{dimensions[1]}")
    except (OSError, ValueError, struct.error) as error:
        print(f"bake_ibl: {error}", file=sys.stderr)
        return 1
    print(f"Baked IBL textures in {time.perf_counter() - start:.2f} s")
    return 0


if __name__ == "__main__":
    sys.exit(main())
