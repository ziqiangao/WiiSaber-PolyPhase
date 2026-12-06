Saber = {
    Ticks = 0,
    MPlusAvalible = false,
    Rotation = nil,
    Yaw = 0,
}

local DegreesToRadians = math.pi / 180
local PitchResponseScale = 1.5
local CorrectionRate = 12.0
local CorrectionFadeGyroStart = 8
local MaxCorrectionGyroSpeed = 25
local CorrectionFadeStart = 55
local CorrectionFadeEnd = 75
local IRCameraHorizontalFovDegrees = 33
local IRYawCorrectionRate = 12.0

local function WrapAngle(angle)
    return (angle + 180) % 360 - 180
end

local function NormalizeQuaternion(q)
    local length = math.sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w)
    if length <= 0 then
        return { x = 0, y = 0, z = 0, w = 1 }
    end
    return {
        x = q.x / length,
        y = q.y / length,
        z = q.z / length,
        w = q.w / length,
    }
end

local function MultiplyQuaternions(a, b)
    return NormalizeQuaternion({
        x = a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
        y = a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
        z = a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w,
        w = a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z,
    })
end

local function EulerToQuaternion(pitch, yaw, roll)
    local halfPitch = pitch * DegreesToRadians * 0.5
    local halfYaw = yaw * DegreesToRadians * 0.5
    local halfRoll = roll * DegreesToRadians * 0.5
    local sx, cx = math.sin(halfPitch), math.cos(halfPitch)
    local sy, cy = math.sin(halfYaw), math.cos(halfYaw)
    local sz, cz = math.sin(halfRoll), math.cos(halfRoll)
    return NormalizeQuaternion({
        x = sx * cy * cz - cx * sy * sz,
        y = cx * sy * cz + sx * cy * sz,
        z = cx * cy * sz - sx * sy * cz,
        w = cx * cy * cz + sx * sy * sz,
    })
end

local function Slerp(a, b, amount)
    local dot = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w
    if dot < 0 then
        b = { x = -b.x, y = -b.y, z = -b.z, w = -b.w }
        dot = -dot
    end
    if dot > 0.9995 then
        return NormalizeQuaternion({
            x = a.x + (b.x - a.x) * amount,
            y = a.y + (b.y - a.y) * amount,
            z = a.z + (b.z - a.z) * amount,
            w = a.w + (b.w - a.w) * amount,
        })
    end

    local angle = math.acos(math.max(-1, math.min(1, dot)))
    local sinAngle = math.sin(angle)
    local aWeight = math.sin((1 - amount) * angle) / sinAngle
    local bWeight = math.sin(amount * angle) / sinAngle
    return NormalizeQuaternion({
        x = a.x * aWeight + b.x * bWeight,
        y = a.y * aWeight + b.y * bWeight,
        z = a.z * aWeight + b.z * bWeight,
        w = a.w * aWeight + b.w * bWeight,
    })
end

function Saber:Create()
    self.Saber = Property.Create(DatumType.Integer,0)
    local rotation = self:GetWorldRotationQuat()
    self.Rotation = NormalizeQuaternion({
        x = rotation.x,
        y = rotation.y,
        z = rotation.z,
        w = rotation.w,
    })
    local worldRotation = self:GetWorldRotationEuler()
    self.Yaw = worldRotation.y
    
end

function Saber:Tick(deltaTime)
    if not Input.IsGamepadConnected(self.Saber) then return end
    self.Ticks = self.Ticks + deltaTime
    if self.MPlusAvalible then
        local pitchRate, rollRate, yawRate = WiiMotionPlus.GetGyro(self.Saber)
        if not pitchRate then
            self.MPlusAvalible = false
            return
        end

        local pitch = pitchRate * PitchResponseScale * DegreesToRadians
        local yaw = yawRate * DegreesToRadians
        local roll = rollRate * DegreesToRadians
        local angularSpeed = math.sqrt(pitch * pitch + yaw * yaw + roll * roll)
        local halfAngle = angularSpeed * deltaTime * 0.5
        if angularSpeed > 0 then
            local scale = math.sin(halfAngle) / angularSpeed
            self.Rotation = MultiplyQuaternions(self.Rotation, {
                x = pitch * scale,
                y = yaw * scale,
                z = roll * scale,
                w = math.cos(halfAngle),
            })
        end
        self.Yaw = self.Yaw + yawRate * deltaTime

        if Input.IsTouchDown(self.Saber) then
            local touchX = Input.GetTouchPositionNormalized(self.Saber)
            local halfFov = IRCameraHorizontalFovDegrees * DegreesToRadians * 0.5
            local targetYaw = -math.atan(touchX * math.tan(halfFov)) /
                DegreesToRadians
            local yawError = WrapAngle(targetYaw - self.Yaw)
            local yawCorrection = yawError *
                (1 - math.exp(-IRYawCorrectionRate * deltaTime))
            self.Yaw = self.Yaw + yawCorrection
            self.Rotation = MultiplyQuaternions(
                EulerToQuaternion(0, yawCorrection, 0), self.Rotation)
        end

        if angularSpeed < MaxCorrectionGyroSpeed * DegreesToRadians then
            local orientation = Input.GetGamepadOrientation(self.Saber)
            local tilt = math.max(math.abs(orientation.x), math.abs(orientation.z))
            local fade = math.max(0, math.min(1,
                (CorrectionFadeEnd - tilt) / (CorrectionFadeEnd - CorrectionFadeStart)))
            local gyroDegreesPerSecond = angularSpeed / DegreesToRadians
            local motionFade = math.max(0, math.min(1,
                (MaxCorrectionGyroSpeed - gyroDegreesPerSecond) /
                (MaxCorrectionGyroSpeed - CorrectionFadeGyroStart)))
            if fade > 0 then
                local target = EulerToQuaternion(orientation.x, self.Yaw, orientation.z)
                local amount = (1 - math.exp(-CorrectionRate * deltaTime)) *
                    fade * motionFade
                self.Rotation = Slerp(self.Rotation, target, amount)
            end
        end

        self:SetWorldRotationQuat(Vec(
            self.Rotation.x, self.Rotation.y, self.Rotation.z, self.Rotation.w))
    end
    if self.Ticks < 1 then return end
    self.Ticks = 0
    WiiMotionPlus.Enable(self.Saber)
    self.MPlusAvalible = WiiMotionPlus.IsAvailable(self.Saber)
    --Log.Debug(tostring(self.MPlusAvalible))
end
