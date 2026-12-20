// The ImWren example. Click beside a line number to add a breakpoint, then
// F10 step over, F11 step into, Shift+F11 step out and F5 continue. While
// paused, hover a name to see its value. Ctrl+S saves and runs it again.

class Canvas {
  foreign static width
  foreign static height
  foreign static circle(x, y, r, hue)
}

class Ball {
  construct new(x, y, vx, vy, r) {
    _x = x
    _y = y
    _vx = vx
    _vy = vy
    _r = r
  }

  update(dt, w, h) {
    _x = _x + _vx * dt
    _y = _y + _vy * dt
    if (_x < _r || _x > w - _r) {
      _vx = -_vx
      _x = _x.clamp(_r, w - _r)
    }
    if (_y < _r || _y > h - _r) {
      _vy = -_vy
      _y = _y.clamp(_r, h - _r)
    }
  }

  draw(hue) { Canvas.circle(_x, _y, _r, hue) }
}

class Game {
  static init() {
    __balls = []
    __frames = 0
    for (i in 0...6) {
      __balls.add(Ball.new(60 + i * 40, 50 + i * 25, 140 - i * 30, 90 + i * 20, 10 + i * 3))
    }
    __settings = { "trail": false, "speed": 1 }
  }

  static update(dt) {
    __frames = __frames + 1
    var w = Canvas.width
    var h = Canvas.height
    var i = 0
    for (ball in __balls) {
      ball.update(dt * __settings["speed"], w, h)
      ball.draw(i / __balls.count)
      i = i + 1
    }
  }
}
