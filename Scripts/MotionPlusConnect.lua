-- Attach this script to an object in the MotionPlus connection scene.
-- It enables MotionPlus for the selected Wii Remote and leaves it enabled
-- when the scene changes so gameplay scripts can read its gyro data.
MotionPlusConnect = {
    Channel = 0,
    RetryInterval = 1,
    RetryTimer = 0,
}

function MotionPlusConnect:Create()
    self.Controller = Property.Create(DatumType.Integer, 1)
    self.RetryTimer = 0
end

function MotionPlusConnect:Start()
    WiiRemote.Disconnect(self.Controller)
end

function MotionPlusConnect:Tick(deltaTime)
    if not Input.IsGamepadConnected(self.Controller) then
        self:SetText("Not Connected")
        return
    end

    self.RetryTimer = self.RetryTimer + deltaTime
    if self.RetryTimer >= self.RetryInterval then
        self.RetryTimer = 0


        -- Always enable MotionPlus to ensure it's active, even if already detected as available
        WiiMotionPlus.Enable(self.Controller)

        if WiiMotionPlus.IsAvailable(self.Controller) then
            self:SetText("OK!")
        else
            self:SetText("Looking for Motion+")
        end
    end
end
