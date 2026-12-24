Saber = {
    Rotation = nil,
    Yaw = 0,
}

local DegreesToRadians = math.pi / 180
local PitchResponseScale = 1.5
local CorrectionRate = 12
local CorrectionFadeGyroStart = 8
local MaxCorrectionGyroSpeed = 25
local CorrectionFadeStart = 55
local CorrectionFadeEnd = 75
local IRCameraHorizontalFovDegrees = 33
local IRYawCorrectionRate = 12

local function Clamp(value, minimum, maximum)
    return math.max(minimum, math.min(maximum, value))
end

local function WrapAngle(angle)
    return (angle + 180) % 360 - 180
end

local function Normalize(q)
    local length = math.sqrt(q.x*q.x + q.y*q.y + q.z*q.z + q.w*q.w)
    if length == 0 then return { x = 0, y = 0, z = 0, w = 1 } end
    return { x = q.x/length, y = q.y/length, z = q.z/length, w = q.w/length }
end

local function Multiply(a, b)
    return Normalize({
        x = a.w*b.x + a.x*b.w + a.y*b.z - a.z*b.y,
        y = a.w*b.y - a.x*b.z + a.y*b.w + a.z*b.x,
        z = a.w*b.z + a.x*b.y - a.y*b.x + a.z*b.w,
        w = a.w*b.w - a.x*b.x - a.y*b.y - a.z*b.z,
    })
end

local function FromEuler(pitch, yaw, roll)
    local hp, hy, hr = pitch*DegreesToRadians/2, yaw*DegreesToRadians/2, roll*DegreesToRadians/2
    local sx, cx = math.sin(hp), math.cos(hp)
    local sy, cy = math.sin(hy), math.cos(hy)
    local sz, cz = math.sin(hr), math.cos(hr)
    return Normalize({
        x = sx*cy*cz - cx*sy*sz,
        y = cx*sy*cz + sx*cy*sz,
        z = cx*cy*sz - sx*sy*cz,
        w = cx*cy*cz + sx*sy*sz,
    })
end

local function Slerp(a, b, amount)
    local dot = a.x*b.x + a.y*b.y + a.z*b.z + a.w*b.w
    if dot < 0 then
        b = { x = -b.x, y = -b.y, z = -b.z, w = -b.w }
        dot = -dot
    end
    if dot > 0.9995 then
        return Normalize({
            x = a.x + (b.x-a.x)*amount, y = a.y + (b.y-a.y)*amount,
            z = a.z + (b.z-a.z)*amount, w = a.w + (b.w-a.w)*amount,
        })
    end
    local angle = math.acos(Clamp(dot, -1, 1))
    local sinAngle = math.sin(angle)
    local wa = math.sin((1-amount)*angle)/sinAngle
    local wb = math.sin(amount*angle)/sinAngle
    return Normalize({
        x = a.x*wa+b.x*wb, y = a.y*wa+b.y*wb,
        z = a.z*wa+b.z*wb, w = a.w*wa+b.w*wb,
    })
end

local function ApplyGyro(self, deltaTime)
    local pitchRate, rollRate, yawRate = WiiMotionPlus.GetGyro(self.Saber)
    if not pitchRate then return false end

    local pitch = pitchRate * PitchResponseScale * DegreesToRadians
    local yaw = yawRate * DegreesToRadians
    local roll = rollRate * DegreesToRadians
    local speed = math.sqrt(pitch*pitch + yaw*yaw + roll*roll)
    if speed > 0 then
        local halfAngle = speed * deltaTime / 2
        local scale = math.sin(halfAngle) / speed
        self.Rotation = Multiply(self.Rotation, {
            x = pitch*scale, y = yaw*scale, z = roll*scale, w = math.cos(halfAngle),
        })
    end
    self.Yaw = self.Yaw + yawRate*deltaTime

    if Input.IsTouchDown(self.Saber) then
        local halfFov = IRCameraHorizontalFovDegrees*DegreesToRadians/2
        local targetYaw = -math.atan(Input.GetTouchPositionNormalized(self.Saber)*math.tan(halfFov))/DegreesToRadians
        local error = WrapAngle(targetYaw-self.Yaw)
        local correction = error*(1-math.exp(-IRYawCorrectionRate*deltaTime))
        self.Yaw = self.Yaw + correction
        self.Rotation = Multiply(FromEuler(0, correction, 0), self.Rotation)
    end

    if speed < MaxCorrectionGyroSpeed*DegreesToRadians then
        local orientation = Input.GetGamepadOrientation(self.Saber)
        local tilt = math.max(math.abs(orientation.x), math.abs(orientation.z))
        local fade = Clamp((CorrectionFadeEnd-tilt)/(CorrectionFadeEnd-CorrectionFadeStart), 0, 1)
        local speedDegrees = speed/DegreesToRadians
        local motionFade = Clamp((MaxCorrectionGyroSpeed-speedDegrees)/
            (MaxCorrectionGyroSpeed-CorrectionFadeGyroStart), 0, 1)
        if fade > 0 then
            local target = FromEuler(orientation.x, self.Yaw, orientation.z)
            local amount = (1-math.exp(-CorrectionRate*deltaTime))*fade*motionFade
            self.Rotation = Slerp(self.Rotation, target, amount)
        end
    end
    return true
end

function Saber:Create()
    self.Saber = Property.Create(DatumType.Integer, 0)
    self.Rotation = Normalize(self:GetWorldRotationQuat())
    self.Yaw = self:GetWorldRotationEuler().y
end

function Saber:Tick(deltaTime)
    if not Input.IsGamepadConnected(self.Saber) then return end
    if ApplyGyro(self, deltaTime) then
        self:SetWorldRotationQuat(Vec(self.Rotation.x, self.Rotation.y, self.Rotation.z, self.Rotation.w))
    end
end
