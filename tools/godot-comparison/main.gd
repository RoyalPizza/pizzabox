extends Node2D

# The same scenes as pizzabox's tools/benchmark.cpp: same window, textures, sprite count and
# scatter formula, vsync off. Each case warms up for a second, then measures for 3 seconds or
# 600 frames. Prints one line per case and quits.

const WINDOW_WIDTH := 1280
const WINDOW_HEIGHT := 720
const SPRITE_SIZE := 16
const TEXTURE_SIZE := 16
const CHECKER_CELL := 4
const CHANNEL_DARK := 96.0 / 255.0
const SCATTER_PRIME_X := 7919
const SCATTER_PRIME_Y := 104729
const WARMUP_USEC := 1_000_000
const MEASURE_USEC := 3_000_000
const MAX_MEASURED_FRAMES := 600
const MIN_MEASURED_FRAMES := 10

enum Mode { DRAW, NODES, MULTIMESH }
enum Content { RECTS, ONE_TEXTURE, MIXED_TEXTURES }

const CASES := [
	{ "name": "sprites 1k, 1 texture", "content": Content.ONE_TEXTURE, "count": 1000 },
	{ "name": "sprites 10k, 1 texture", "content": Content.ONE_TEXTURE, "count": 10000 },
	{ "name": "sprites 100k, 1 texture", "content": Content.ONE_TEXTURE, "count": 100000 },
	{ "name": "sprites 10k, 3 textures mixed", "content": Content.MIXED_TEXTURES, "count": 10000 },
	{ "name": "rects 10k", "content": Content.RECTS, "count": 10000 },
	{ "name": "rects 100k", "content": Content.RECTS, "count": 100000 },
]

const MODES := [Mode.DRAW, Mode.NODES, Mode.MULTIMESH]
const MODE_NAMES := { Mode.DRAW: "draw", Mode.NODES: "nodes", Mode.MULTIMESH: "multimesh" }

var textures: Array[Texture2D] = []
var white: Texture2D
var case_index := 0
var mode_index := 0
var frame := 0
var case_start_usec := 0
var last_frame_usec := 0
var measure_start_usec := 0
var frame_times: PackedFloat64Array = []
var gpu_total := 0.0
var cpu_render_total := 0.0
var current_content := Content.ONE_TEXTURE
var current_count := 0
var current_mode := Mode.DRAW
var sprite_nodes: Array[Sprite2D] = []
var multimesh_nodes: Array[MultiMeshInstance2D] = []
var multimesh_buffers: Array[PackedFloat32Array] = []


func _ready() -> void:
	DisplayServer.window_set_vsync_mode(DisplayServer.VSYNC_DISABLED)
	Engine.max_fps = 0
	RenderingServer.viewport_set_measure_render_time(get_viewport().get_viewport_rid(), true)
	var tints := [Color(1.0, 0.3, 0.3), Color(0.3, 1.0, 0.3), Color(0.3, 0.3, 1.0)]
	for tint in tints:
		textures.append(_make_checker(tint))
	var white_image := Image.create(1, 1, false, Image.FORMAT_RGBA8)
	white_image.fill(Color.WHITE)
	white = ImageTexture.create_from_image(white_image)
	print("godot %s, renderer %s" % [Engine.get_version_info().string,
			RenderingServer.get_current_rendering_method()])
	_start_case()


func _make_checker(tint: Color) -> Texture2D:
	var image := Image.create(TEXTURE_SIZE, TEXTURE_SIZE, false, Image.FORMAT_RGBA8)
	for y in TEXTURE_SIZE:
		for x in TEXTURE_SIZE:
			var light := ((x / CHECKER_CELL) + (y / CHECKER_CELL)) % 2 == 0
			var level := 1.0 if light else CHANNEL_DARK
			image.set_pixel(x, y, Color(level * tint.r, level * tint.g, level * tint.b))
	return ImageTexture.create_from_image(image)


func _scatter(index: int) -> Vector2:
	var range_x := WINDOW_WIDTH - SPRITE_SIZE
	var range_y := WINDOW_HEIGHT - SPRITE_SIZE
	return Vector2((index * SCATTER_PRIME_X + frame) % range_x,
			(index * SCATTER_PRIME_Y + frame / 2) % range_y)


func _texture_for(index: int) -> Texture2D:
	match current_content:
		Content.RECTS:
			return white
		Content.MIXED_TEXTURES:
			return textures[index % textures.size()]
		_:
			return textures[0]


func _color_for(index: int) -> Color:
	if current_content == Content.RECTS:
		return Color(float(index % 7) / 7.0, 0.6, 0.9)
	return Color.WHITE


func _start_case() -> void:
	var case: Dictionary = CASES[case_index]
	current_content = case["content"]
	current_count = case["count"]
	current_mode = MODES[mode_index]
	frame = 0
	frame_times.clear()
	gpu_total = 0.0
	cpu_render_total = 0.0
	case_start_usec = Time.get_ticks_usec()
	last_frame_usec = case_start_usec
	measure_start_usec = 0

	match current_mode:
		Mode.NODES:
			for index in current_count:
				var sprite := Sprite2D.new()
				sprite.texture = _texture_for(index)
				sprite.centered = false
				sprite.modulate = _color_for(index)
				if current_content == Content.RECTS:
					sprite.scale = Vector2(SPRITE_SIZE, SPRITE_SIZE)
				add_child(sprite)
				sprite_nodes.append(sprite)
		Mode.MULTIMESH:
			# One multimesh per texture; instances keep the draw order of their texture only.
			var texture_count := 3 if current_content == Content.MIXED_TEXTURES else 1
			for texture_index in texture_count:
				var quad := QuadMesh.new()
				quad.size = Vector2(SPRITE_SIZE, -SPRITE_SIZE)
				var multimesh := MultiMesh.new()
				multimesh.transform_format = MultiMesh.TRANSFORM_2D
				multimesh.use_colors = true
				multimesh.mesh = quad
				var instances := current_count / texture_count
				multimesh.instance_count = instances
				var node := MultiMeshInstance2D.new()
				node.multimesh = multimesh
				node.texture = white if current_content == Content.RECTS else textures[texture_index]
				add_child(node)
				multimesh_nodes.append(node)
				var buffer := PackedFloat32Array()
				buffer.resize(instances * 12)
				multimesh_buffers.append(buffer)


func _end_case() -> void:
	for sprite in sprite_nodes:
		sprite.queue_free()
	sprite_nodes.clear()
	for node in multimesh_nodes:
		node.queue_free()
	multimesh_nodes.clear()
	multimesh_buffers.clear()
	queue_redraw()


func _process(_delta: float) -> void:
	var now := Time.get_ticks_usec()
	var frame_usec := now - last_frame_usec
	last_frame_usec = now

	if now - case_start_usec >= WARMUP_USEC:
		if measure_start_usec == 0:
			measure_start_usec = now
		else:
			frame_times.append(frame_usec / 1000.0)
			var viewport := get_viewport().get_viewport_rid()
			gpu_total += RenderingServer.viewport_get_measured_render_time_gpu(viewport)
			cpu_render_total += RenderingServer.viewport_get_measured_render_time_cpu(viewport)
			var enough_time := now - measure_start_usec >= MEASURE_USEC
			if (enough_time and frame_times.size() >= MIN_MEASURED_FRAMES) \
					or frame_times.size() >= MAX_MEASURED_FRAMES:
				_report()
				_next_case()
				return

	frame += 1
	_update_scene()


func _update_scene() -> void:
	match current_mode:
		Mode.DRAW:
			queue_redraw()
		Mode.NODES:
			for index in sprite_nodes.size():
				sprite_nodes[index].position = _scatter(index)
		Mode.MULTIMESH:
			var texture_count := multimesh_nodes.size()
			for texture_index in texture_count:
				var buffer := multimesh_buffers[texture_index]
				var instances := multimesh_nodes[texture_index].multimesh.instance_count
				for instance in instances:
					var index := instance * texture_count + texture_index
					var position := _scatter(index) + Vector2(SPRITE_SIZE, SPRITE_SIZE) / 2.0
					var color := _color_for(index)
					var offset := instance * 12
					buffer[offset + 0] = 1.0
					buffer[offset + 1] = 0.0
					buffer[offset + 2] = 0.0
					buffer[offset + 3] = position.x
					buffer[offset + 4] = 0.0
					buffer[offset + 5] = 1.0
					buffer[offset + 6] = 0.0
					buffer[offset + 7] = position.y
					buffer[offset + 8] = color.r
					buffer[offset + 9] = color.g
					buffer[offset + 10] = color.b
					buffer[offset + 11] = color.a
				multimesh_nodes[texture_index].multimesh.buffer = buffer


func _draw() -> void:
	if current_mode != Mode.DRAW or frame == 0:
		return
	var size := Vector2(SPRITE_SIZE, SPRITE_SIZE)
	for index in current_count:
		draw_texture_rect(_texture_for(index), Rect2(_scatter(index), size), false,
				_color_for(index))


func _report() -> void:
	var count := frame_times.size()
	var total := 0.0
	for time in frame_times:
		total += time
	var sorted := frame_times.duplicate()
	sorted.sort()
	var average := total / count
	var p99: float = sorted[int((count - 1) * 0.99)]
	var line := "%-30s %-9s avg %7.3f  p99 %7.3f  max %8.3f  render cpu %6.3f  gpu %6.3f ms  %7.1f fps" % [
			CASES[case_index]["name"], MODE_NAMES[current_mode], average, p99,
			sorted[count - 1], cpu_render_total / count, gpu_total / count, 1000.0 / average]
	print(line)


func _next_case() -> void:
	_end_case()
	mode_index += 1
	if mode_index >= MODES.size():
		mode_index = 0
		case_index += 1
	if case_index >= CASES.size():
		get_tree().quit()
		return
	_start_case()
