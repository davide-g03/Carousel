#! /usr/bin/env python3
import argparse
import os
from PIL import Image

def split_cubemap(image_path, output_dir):
	if not os.path.exists(image_path):
		print(f"Error: file '{image_path}' does not exist.")
		return

	try:
		img = Image.open(image_path)
	except Exception as e:
		print(f"Failed to open image: {e}")
		return

	width, height = img.size

	face_multipliers = {}
	rotations = {}
	face_size = 0

	if abs((width / 4) - (height / 3)) < 1e-3:
		face_size = width // 4
		print(f"Detected HORIZONTAL layout (4x3). Face size: {face_size}x{face_size}")
		
		# Semplici moltiplicatori (colonna, riga)
		face_multipliers = {
			'posx': (2, 1),  # right
			'negx': (0, 1),  # left
			'posy': (1, 0),  # top
			'negy': (1, 2),  # bottom
			'posz': (1, 1),  # front
			'negz': (3, 1),  # back
		}
		rotations = {}

	elif abs((width / 3) - (height / 4)) < 1e-3:
		face_size = width // 3
		print(f"Detected VERTICAL layout (3x4). Face size: {face_size}x{face_size}")
		
		# Semplici moltiplicatori (colonna, riga)
		face_multipliers = {
			'posy': (1, 0),  # top
			'negx': (0, 1),  # left
			'posz': (1, 1),  # front
			'posx': (2, 1),  # right
			'negy': (1, 2),  # bottom
			'negz': (1, 3),  # back
		}
		
		rotations = {
			'negz': 180
		}
		
	else:
		print(f"Error: invalid image proportions ({width}x{height}). Must match 4:3 or 3:4 aspect ratio.")
		return

	os.makedirs(output_dir, exist_ok=True)

	for face_name, (mx, my) in face_multipliers.items():
		x = mx * face_size
		y = my * face_size
		
		cropped = img.crop((x, y, x + face_size, y + face_size))
		
		if face_name in rotations:
			cropped = cropped.rotate(rotations[face_name])
			
		output_path = os.path.join(output_dir, f"{face_name}.png")
		cropped.save(output_path)
		print(f" -> Saved: {output_path}")

	print(f"\n[OK] Skybox faces have been saved to '{output_dir}'.")

def main():
	parser = argparse.ArgumentParser(description="Split skybox into six cube face images using OpenGL conventions.")
	parser.add_argument("input_img", help="Skybox cruciform image path.")
	parser.add_argument("--output_dir", default=".", help="Directory to save the six face images.")
	args = parser.parse_args()

	split_cubemap(args.input_img, args.output_dir)

if __name__ == "__main__":
	main()
